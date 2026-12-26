#include "stdlib_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum : size_t {
    JSON_MAX_DEPTH = 64,
};

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} JsonBuf;

static void jbuf_init(JsonBuf* b) {
    b->data = nullptr;
    b->len = 0;
    b->cap = 0;
}

static void jbuf_free(JsonBuf* b) {
    free(b->data);
    b->data = nullptr;
    b->len = 0;
    b->cap = 0;
}

static bool jbuf_append_n(JsonBuf* b, const char* s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t new_cap = b->cap < 64 ? 64 : b->cap;
        while (new_cap < b->len + n + 1) new_cap *= 2;
        char* next = (char*)realloc(b->data, new_cap);
        if (next == nullptr) return false;
        b->data = next;
        b->cap = new_cap;
    }
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return true;
}

static bool jbuf_append_cstr(JsonBuf* b, const char* s) {
    return jbuf_append_n(b, s, strlen(s));
}

static bool jbuf_append_char(JsonBuf* b, char c) {
    return jbuf_append_n(b, &c, 1);
}

static bool jbuf_indent(JsonBuf* b, size_t depth) {
    for (size_t i = 0; i < depth; i++) {
        if (!jbuf_append_n(b, "  ", 2)) return false;
    }
    return true;
}

static bool jbuf_append_json_string(JsonBuf* b, const char* s, size_t len) {
    if (!jbuf_append_char(b, '"')) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        switch (ch) {
            case '"':  if (!jbuf_append_n(b, "\\\"", 2)) return false; break;
            case '\\': if (!jbuf_append_n(b, "\\\\", 2)) return false; break;
            case '\b': if (!jbuf_append_n(b, "\\b", 2)) return false; break;
            case '\f': if (!jbuf_append_n(b, "\\f", 2)) return false; break;
            case '\n': if (!jbuf_append_n(b, "\\n", 2)) return false; break;
            case '\r': if (!jbuf_append_n(b, "\\r", 2)) return false; break;
            case '\t': if (!jbuf_append_n(b, "\\t", 2)) return false; break;
            default:
                if (ch < 0x20) {
                    char esc[8];
                    snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)ch);
                    if (!jbuf_append_n(b, esc, 6)) return false;
                } else {
                    if (!jbuf_append_char(b, (char)ch)) return false;
                }
                break;
        }
    }
    return jbuf_append_char(b, '"');
}

typedef struct {
    JustVM* vm;
    JsonBuf* out;
    bool pretty;
    const JustObjTable* seen[JSON_MAX_DEPTH];
    size_t depth;
} EncodeCtx;

static int cmp_obj_str_ptr(const void* a, const void* b) {
    const JustObjString* sa = *(const JustObjString* const*)a;
    const JustObjString* sb = *(const JustObjString* const*)b;
    size_t min_len = sa->length < sb->length ? sa->length : sb->length;
    int c = memcmp(sa->chars, sb->chars, min_len);
    if (c != 0) return c;
    if (sa->length < sb->length) return -1;
    if (sa->length > sb->length) return 1;
    return 0;
}

static bool table_is_json_array(const JustObjTable* tbl, size_t* out_len) {
    size_t live = just_table_total_live(tbl);
    if (live == 0) {
        return false;
    }
    if (just_table_array_len(tbl) != live) {
        return false;
    }
    *out_len = live;
    return true;
}

static bool encode_value(EncodeCtx* ctx, JustValue val) {
    if (JUST_IS_NIL(val)) {
        return jbuf_append_cstr(ctx->out, "null");
    }
    if (JUST_IS_BOOL(val)) {
        return jbuf_append_cstr(ctx->out, JUST_AS_BOOL(val) ? "true" : "false");
    }
    if (JUST_IS_NUMBER(val)) {
        double num = JUST_AS_NUMBER(val);
        if (isnan(num) || isinf(num)) {
            just_vm_runtime_error(ctx->vm, "json.encode: cannot encode NaN or Infinity.");
            return false;
        }
        char num_buf[64];
        int n = snprintf(num_buf, sizeof(num_buf), "%.15g", num);
        return jbuf_append_n(ctx->out, num_buf, n > 0 ? (size_t)n : 0);
    }
    if (JUST_IS_STRING(val)) {
        JustObjString* s = JUST_AS_STRING(val);
        return jbuf_append_json_string(ctx->out, s->chars, s->length);
    }
    if (!JUST_IS_TABLE(val)) {
        just_vm_runtime_error(ctx->vm, "json.encode: cannot serialize %s.", just_value_type_name(val));
        return false;
    }

    const JustObjTable* tbl = JUST_AS_TABLE(val);
    if (ctx->depth >= JSON_MAX_DEPTH) {
        just_vm_runtime_error(ctx->vm, "json.encode: max nesting depth (%zu) exceeded.", JSON_MAX_DEPTH);
        return false;
    }
    for (size_t i = 0; i < ctx->depth; i++) {
        if (ctx->seen[i] == tbl) {
            just_vm_runtime_error(ctx->vm, "json.encode: circular table reference detected.");
            return false;
        }
    }
    ctx->seen[ctx->depth++] = tbl;

    size_t arr_len = 0;
    if (table_is_json_array(tbl, &arr_len)) {
        if (!jbuf_append_char(ctx->out, '[')) { ctx->depth--; return false; }
        for (size_t i = 0; i < arr_len; i++) {
            if (i > 0 && !jbuf_append_char(ctx->out, ',')) { ctx->depth--; return false; }
            if (ctx->pretty) {
                if (!jbuf_append_char(ctx->out, '\n') || !jbuf_indent(ctx->out, ctx->depth)) {
                    ctx->depth--;
                    return false;
                }
            }
            JustValue elem = JUST_NIL();
            (void)just_table_rawget(tbl, JUST_NUMBER((double)i), &elem);
            if (!encode_value(ctx, elem)) { ctx->depth--; return false; }
        }
        if (ctx->pretty) {
            if (!jbuf_append_char(ctx->out, '\n') || !jbuf_indent(ctx->out, ctx->depth - 1)) {
                ctx->depth--;
                return false;
            }
        }
        ctx->depth--;
        return jbuf_append_char(ctx->out, ']');
    }

    // Object encoding: collect & sort string keys for deterministic output.
    size_t live = just_table_total_live(tbl);
    if (live == 0) {
        ctx->depth--;
        return jbuf_append_n(ctx->out, "{}", 2);
    }
    if (tbl->array_live > 0) {
        ctx->depth--;
        just_vm_runtime_error(ctx->vm, "json.encode: object keys must be strings.");
        return false;
    }

    const JustObjString** keys = (const JustObjString**)malloc(sizeof(JustObjString*) * live);
    if (keys == nullptr) {
        ctx->depth--;
        just_vm_runtime_error(ctx->vm, "json.encode: out of memory.");
        return false;
    }
    size_t kcount = 0;
    for (size_t i = 0; i < tbl->entries.capacity; i++) {
        const JustTableEntry* e = &tbl->entries.entries[i];
        if (!JUST_IS_NIL(e->key)) {
            if (!JUST_IS_STRING(e->key)) {
                free(keys);
                ctx->depth--;
                just_vm_runtime_error(ctx->vm, "json.encode: object keys must be strings.");
                return false;
            }
            keys[kcount++] = JUST_AS_STRING(e->key);
        }
    }
    qsort(keys, kcount, sizeof(JustObjString*), cmp_obj_str_ptr);

    if (!jbuf_append_char(ctx->out, '{')) { free(keys); ctx->depth--; return false; }
    for (size_t i = 0; i < kcount; i++) {
        if (i > 0 && !jbuf_append_char(ctx->out, ',')) { free(keys); ctx->depth--; return false; }
        if (ctx->pretty) {
            if (!jbuf_append_char(ctx->out, '\n') || !jbuf_indent(ctx->out, ctx->depth)) {
                free(keys);
                ctx->depth--;
                return false;
            }
        }
        if (!jbuf_append_json_string(ctx->out, keys[i]->chars, keys[i]->length)) {
            free(keys);
            ctx->depth--;
            return false;
        }
        if (!jbuf_append_cstr(ctx->out, ctx->pretty ? ": " : ":")) {
            free(keys);
            ctx->depth--;
            return false;
        }
        JustValue v = JUST_NIL();
        (void)just_table_rawget(tbl, JUST_OBJ((JustObj*)keys[i]), &v);
        if (!encode_value(ctx, v)) {
            free(keys);
            ctx->depth--;
            return false;
        }
    }
    free(keys);
    if (ctx->pretty) {
        if (!jbuf_append_char(ctx->out, '\n') || !jbuf_indent(ctx->out, ctx->depth - 1)) {
            ctx->depth--;
            return false;
        }
    }
    ctx->depth--;
    return jbuf_append_char(ctx->out, '}');
}

static int json_encode(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1) {
        just_vm_runtime_error(vm, "json.encode expects (value [, pretty]).");
        return -1;
    }
    bool pretty = (argc >= 2) ? !just_value_is_falsy(argv[1]) : false;
    JsonBuf out;
    jbuf_init(&out);
    EncodeCtx ctx = { .vm = vm, .out = &out, .pretty = pretty, .depth = 0 };
    if (!encode_value(&ctx, argv[0])) {
        jbuf_free(&out);
        return -1;
    }
    JustObjString* res = just_string_copy(&vm->heap, out.data != nullptr ? out.data : "", out.len);
    jbuf_free(&out);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

typedef struct {
    JustVM* vm;
    const char* src;
    const char* p;
    const char* end;
    size_t depth;
} DecodeCtx;

static void jdec_skip_ws(DecodeCtx* ctx) {
    while (ctx->p < ctx->end) {
        char c = *ctx->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ctx->p++;
        } else {
            break;
        }
    }
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool jdec_read_hex4(DecodeCtx* ctx, uint32_t* out) {
    if (ctx->p + 4 > ctx->end) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int d = hex_val(ctx->p[i]);
        if (d < 0) return false;
        v = (v << 4) | (uint32_t)d;
    }
    ctx->p += 4;
    *out = v;
    return true;
}

static void jbuf_append_utf8(JsonBuf* b, uint32_t cp) {
    if (cp <= 0x7F) {
        (void)jbuf_append_char(b, (char)cp);
    } else if (cp <= 0x7FF) {
        (void)jbuf_append_char(b, (char)(0xC0 | (cp >> 6)));
        (void)jbuf_append_char(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        (void)jbuf_append_char(b, (char)(0xE0 | (cp >> 12)));
        (void)jbuf_append_char(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        (void)jbuf_append_char(b, (char)(0x80 | (cp & 0x3F)));
    } else {
        (void)jbuf_append_char(b, (char)(0xF0 | (cp >> 18)));
        (void)jbuf_append_char(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
        (void)jbuf_append_char(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        (void)jbuf_append_char(b, (char)(0x80 | (cp & 0x3F)));
    }
}

static JustObjString* jdec_parse_string(DecodeCtx* ctx) {
    if (ctx->p >= ctx->end || *ctx->p != '"') {
        just_vm_runtime_error(ctx->vm, "json.decode: expected '\"'.");
        return nullptr;
    }
    ctx->p++; // skip '"'
    JsonBuf sb;
    jbuf_init(&sb);

    while (ctx->p < ctx->end) {
        unsigned char c = (unsigned char)*ctx->p++;
        if (c == '"') {
            JustObjString* s = just_string_copy(&ctx->vm->heap, sb.data != nullptr ? sb.data : "", sb.len);
            jbuf_free(&sb);
            return s;
        }
        if (c < 0x20) {
            jbuf_free(&sb);
            just_vm_runtime_error(ctx->vm, "json.decode: unescaped control character in string.");
            return nullptr;
        }
        if (c == '\\') {
            if (ctx->p >= ctx->end) {
                jbuf_free(&sb);
                just_vm_runtime_error(ctx->vm, "json.decode: unterminated escape sequence.");
                return nullptr;
            }
            char esc = *ctx->p++;
            switch (esc) {
                case '"':  (void)jbuf_append_char(&sb, '"'); break;
                case '\\': (void)jbuf_append_char(&sb, '\\'); break;
                case '/':  (void)jbuf_append_char(&sb, '/'); break;
                case 'b':  (void)jbuf_append_char(&sb, '\b'); break;
                case 'f':  (void)jbuf_append_char(&sb, '\f'); break;
                case 'n':  (void)jbuf_append_char(&sb, '\n'); break;
                case 'r':  (void)jbuf_append_char(&sb, '\r'); break;
                case 't':  (void)jbuf_append_char(&sb, '\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!jdec_read_hex4(ctx, &cp)) {
                        jbuf_free(&sb);
                        just_vm_runtime_error(ctx->vm, "json.decode: invalid \\uXXXX escape.");
                        return nullptr;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (ctx->p + 2 <= ctx->end && ctx->p[0] == '\\' && ctx->p[1] == 'u') {
                            ctx->p += 2;
                            uint32_t lo = 0;
                            if (!jdec_read_hex4(ctx, &lo) || lo < 0xDC00 || lo > 0xDFFF) {
                                jbuf_free(&sb);
                                just_vm_runtime_error(ctx->vm, "json.decode: invalid UTF-16 surrogate pair.");
                                return nullptr;
                            }
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                        }
                    }
                    jbuf_append_utf8(&sb, cp);
                    break;
                }
                default:
                    jbuf_free(&sb);
                    just_vm_runtime_error(ctx->vm, "json.decode: invalid escape '\\%c'.", esc);
                    return nullptr;
            }
        } else {
            (void)jbuf_append_char(&sb, (char)c);
        }
    }

    jbuf_free(&sb);
    just_vm_runtime_error(ctx->vm, "json.decode: unterminated string.");
    return nullptr;
}

static bool jdec_parse_value(DecodeCtx* ctx, JustValue* out);

static bool jdec_parse_array(DecodeCtx* ctx, JustValue* out) {
    if (ctx->depth >= JSON_MAX_DEPTH) {
        just_vm_runtime_error(ctx->vm, "json.decode: max nesting depth (%zu) exceeded.", JSON_MAX_DEPTH);
        return false;
    }
    ctx->depth++;
    ctx->p++; // '['
    JustObjTable* arr = just_table_new(&ctx->vm->heap);
    jdec_skip_ws(ctx);
    if (ctx->p < ctx->end && *ctx->p == ']') {
        ctx->p++;
        ctx->depth--;
        *out = JUST_OBJ(arr);
        return true;
    }
    double idx = 0.0;
    for (;;) {
        JustValue elem = JUST_NIL();
        if (!jdec_parse_value(ctx, &elem)) {
            ctx->depth--;
            return false;
        }
        (void)just_table_rawset(&ctx->vm->heap, arr, JUST_NUMBER(idx), elem);
        idx += 1.0;
        jdec_skip_ws(ctx);
        if (ctx->p < ctx->end && *ctx->p == ',') {
            ctx->p++;
            continue;
        }
        if (ctx->p < ctx->end && *ctx->p == ']') {
            ctx->p++;
            ctx->depth--;
            *out = JUST_OBJ(arr);
            return true;
        }
        ctx->depth--;
        just_vm_runtime_error(ctx->vm, "json.decode: expected ',' or ']' in array.");
        return false;
    }
}

static bool jdec_parse_object(DecodeCtx* ctx, JustValue* out) {
    if (ctx->depth >= JSON_MAX_DEPTH) {
        just_vm_runtime_error(ctx->vm, "json.decode: max nesting depth (%zu) exceeded.", JSON_MAX_DEPTH);
        return false;
    }
    ctx->depth++;
    ctx->p++; // '{'
    JustObjTable* obj = just_table_new(&ctx->vm->heap);
    jdec_skip_ws(ctx);
    if (ctx->p < ctx->end && *ctx->p == '}') {
        ctx->p++;
        ctx->depth--;
        *out = JUST_OBJ(obj);
        return true;
    }
    for (;;) {
        jdec_skip_ws(ctx);
        JustObjString* key = jdec_parse_string(ctx);
        if (key == nullptr) {
            ctx->depth--;
            return false;
        }
        jdec_skip_ws(ctx);
        if (ctx->p >= ctx->end || *ctx->p != ':') {
            ctx->depth--;
            just_vm_runtime_error(ctx->vm, "json.decode: expected ':' after object key.");
            return false;
        }
        ctx->p++;
        JustValue val = JUST_NIL();
        if (!jdec_parse_value(ctx, &val)) {
            ctx->depth--;
            return false;
        }
        (void)just_table_rawset(&ctx->vm->heap, obj, JUST_OBJ(key), val);
        jdec_skip_ws(ctx);
        if (ctx->p < ctx->end && *ctx->p == ',') {
            ctx->p++;
            continue;
        }
        if (ctx->p < ctx->end && *ctx->p == '}') {
            ctx->p++;
            ctx->depth--;
            *out = JUST_OBJ(obj);
            return true;
        }
        ctx->depth--;
        just_vm_runtime_error(ctx->vm, "json.decode: expected ',' or '}' in object.");
        return false;
    }
}

static bool jdec_parse_number(DecodeCtx* ctx, JustValue* out) {
    const char* start = ctx->p;
    if (ctx->p < ctx->end && *ctx->p == '-') ctx->p++;
    if (ctx->p >= ctx->end) {
        just_vm_runtime_error(ctx->vm, "json.decode: invalid number.");
        return false;
    }
    if (*ctx->p == '0') {
        ctx->p++;
    } else if (*ctx->p >= '1' && *ctx->p <= '9') {
        while (ctx->p < ctx->end && isdigit((unsigned char)*ctx->p)) ctx->p++;
    } else {
        just_vm_runtime_error(ctx->vm, "json.decode: invalid number.");
        return false;
    }
    if (ctx->p < ctx->end && *ctx->p == '.') {
        ctx->p++;
        if (ctx->p >= ctx->end || !isdigit((unsigned char)*ctx->p)) {
            just_vm_runtime_error(ctx->vm, "json.decode: expected digit after decimal point.");
            return false;
        }
        while (ctx->p < ctx->end && isdigit((unsigned char)*ctx->p)) ctx->p++;
    }
    if (ctx->p < ctx->end && (*ctx->p == 'e' || *ctx->p == 'E')) {
        ctx->p++;
        if (ctx->p < ctx->end && (*ctx->p == '+' || *ctx->p == '-')) ctx->p++;
        if (ctx->p >= ctx->end || !isdigit((unsigned char)*ctx->p)) {
            just_vm_runtime_error(ctx->vm, "json.decode: invalid exponent in number.");
            return false;
        }
        while (ctx->p < ctx->end && isdigit((unsigned char)*ctx->p)) ctx->p++;
    }

    size_t len = (size_t)(ctx->p - start);
    char buf[128];
    if (len >= sizeof(buf)) {
        just_vm_runtime_error(ctx->vm, "json.decode: number literal too long.");
        return false;
    }
    memcpy(buf, start, len);
    buf[len] = '\0';
    *out = JUST_NUMBER(strtod(buf, nullptr));
    return true;
}

static bool jdec_parse_value(DecodeCtx* ctx, JustValue* out) {
    jdec_skip_ws(ctx);
    if (ctx->p >= ctx->end) {
        just_vm_runtime_error(ctx->vm, "json.decode: unexpected end of JSON input.");
        return false;
    }
    char c = *ctx->p;
    if (c == '{') return jdec_parse_object(ctx, out);
    if (c == '[') return jdec_parse_array(ctx, out);
    if (c == '"') {
        JustObjString* s = jdec_parse_string(ctx);
        if (s == nullptr) return false;
        *out = JUST_OBJ(s);
        return true;
    }
    if (c == 't' && ctx->p + 4 <= ctx->end && memcmp(ctx->p, "true", 4) == 0) {
        ctx->p += 4;
        *out = JUST_BOOL(true);
        return true;
    }
    if (c == 'f' && ctx->p + 5 <= ctx->end && memcmp(ctx->p, "false", 5) == 0) {
        ctx->p += 5;
        *out = JUST_BOOL(false);
        return true;
    }
    if (c == 'n' && ctx->p + 4 <= ctx->end && memcmp(ctx->p, "null", 4) == 0) {
        ctx->p += 4;
        *out = JUST_NIL();
        return true;
    }
    if (c == '-' || isdigit((unsigned char)c)) {
        return jdec_parse_number(ctx, out);
    }
    just_vm_runtime_error(ctx->vm, "json.decode: unexpected character '%c'.", c);
    return false;
}

static int json_decode(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "json.decode expects a JSON string.");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    DecodeCtx ctx = {
        .vm = vm,
        .src = s->chars,
        .p = s->chars,
        .end = s->chars + s->length,
        .depth = 0,
    };

    vm->heap.gc_suppress_depth++;
    JustValue res = JUST_NIL();
    if (!jdec_parse_value(&ctx, &res)) {
        vm->heap.gc_suppress_depth--;
        return -1;
    }
    jdec_skip_ws(&ctx);
    if (ctx.p != ctx.end) {
        vm->heap.gc_suppress_depth--;
        just_vm_runtime_error(vm, "json.decode: unexpected trailing characters.");
        return -1;
    }
    just_vm_push(vm, res);
    vm->heap.gc_suppress_depth--;
    return 1;
}

JustObjTable* just_build_std_json(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, t, "encode", json_encode);
    just_stdlib_set_fn(vm, t, "decode", json_decode);
    just_table_make_readonly(t);
    return t;
}
