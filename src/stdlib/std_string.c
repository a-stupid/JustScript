#include "stdlib_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int str_len(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "string.len expects a string.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER((double)JUST_AS_STRING(argv[0])->length));
    return 1;
}

static int str_upper(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "string.upper expects a string.");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    char* buf = JUST_ALLOCATE(&vm->heap, char, s->length + 1);
    for (size_t i = 0; i < s->length; i++) {
        buf[i] = (char)toupper((unsigned char)s->chars[i]);
    }
    buf[s->length] = '\0';
    JustObjString* res = just_string_copy(&vm->heap, buf, s->length);
    JUST_FREE_ARRAY(&vm->heap, char, buf, s->length + 1);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int str_lower(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "string.lower expects a string.");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    char* buf = JUST_ALLOCATE(&vm->heap, char, s->length + 1);
    for (size_t i = 0; i < s->length; i++) {
        buf[i] = (char)tolower((unsigned char)s->chars[i]);
    }
    buf[s->length] = '\0';
    JustObjString* res = just_string_copy(&vm->heap, buf, s->length);
    JUST_FREE_ARRAY(&vm->heap, char, buf, s->length + 1);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int str_sub(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_NUMBER(argv[1])) {
        just_vm_runtime_error(vm, "string.sub expects (string, start [, end]).");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    ptrdiff_t len = (ptrdiff_t)s->length;
    ptrdiff_t start = (ptrdiff_t)JUST_AS_NUMBER(argv[1]);
    ptrdiff_t end = (argc >= 3 && JUST_IS_NUMBER(argv[2])) ? (ptrdiff_t)JUST_AS_NUMBER(argv[2]) : len;

    if (start < 0) start += len;
    if (end < 0) end += len;
    if (start < 0) start = 0;
    if (end > len) end = len;
    if (start >= end) {
        just_vm_push(vm, JUST_OBJ(just_string_copy(&vm->heap, "", 0)));
        return 1;
    }
    JustObjString* res = just_string_copy(&vm->heap, s->chars + start, (size_t)(end - start));
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int str_contains(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "string.contains expects (string, string).");
        return -1;
    }
    JustObjString* hay = JUST_AS_STRING(argv[0]);
    JustObjString* ndl = JUST_AS_STRING(argv[1]);
    if (ndl->length == 0) {
        just_vm_push(vm, JUST_BOOL(true));
        return 1;
    }
    bool found = false;
    if (ndl->length <= hay->length) {
        for (size_t i = 0; i + ndl->length <= hay->length; i++) {
            if (memcmp(hay->chars + i, ndl->chars, ndl->length) == 0) {
                found = true;
                break;
            }
        }
    }
    just_vm_push(vm, JUST_BOOL(found));
    return 1;
}

static int str_starts_with(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "string.starts_with expects (string, prefix).");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    JustObjString* pre = JUST_AS_STRING(argv[1]);
    bool ok = s->length >= pre->length && memcmp(s->chars, pre->chars, pre->length) == 0;
    just_vm_push(vm, JUST_BOOL(ok));
    return 1;
}

static int str_ends_with(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "string.ends_with expects (string, suffix).");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    JustObjString* suf = JUST_AS_STRING(argv[1]);
    bool ok = s->length >= suf->length &&
              memcmp(s->chars + (s->length - suf->length), suf->chars, suf->length) == 0;
    just_vm_push(vm, JUST_BOOL(ok));
    return 1;
}

static int str_trim(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "string.trim expects a string.");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    size_t start = 0;
    while (start < s->length && isspace((unsigned char)s->chars[start])) start++;
    size_t end = s->length;
    while (end > start && isspace((unsigned char)s->chars[end - 1])) end--;
    just_vm_push(vm, JUST_OBJ(just_string_copy(&vm->heap, s->chars + start, end - start)));
    return 1;
}

static int str_split(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "string.split expects (string, sep).");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    JustObjString* sep = JUST_AS_STRING(argv[1]);

    vm->heap.gc_suppress_depth++;
    JustObjTable* out = just_table_new(&vm->heap);
    double out_idx = 0.0;

    if (sep->length == 0) {
        for (size_t i = 0; i < s->length; i++) {
            JustObjString* ch = just_string_copy(&vm->heap, s->chars + i, 1);
            (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(out_idx), JUST_OBJ(ch));
            out_idx += 1.0;
        }
    } else {
        size_t pos = 0;
        while (pos <= s->length) {
            size_t found = s->length + 1;
            if (pos + sep->length <= s->length) {
                for (size_t i = pos; i + sep->length <= s->length; i++) {
                    if (memcmp(s->chars + i, sep->chars, sep->length) == 0) {
                        found = i;
                        break;
                    }
                }
            }
            if (found <= s->length) {
                JustObjString* part = just_string_copy(&vm->heap, s->chars + pos, found - pos);
                (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(out_idx), JUST_OBJ(part));
                out_idx += 1.0;
                pos = found + sep->length;
            } else {
                JustObjString* part = just_string_copy(&vm->heap, s->chars + pos, s->length - pos);
                (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(out_idx), JUST_OBJ(part));
                break;
            }
        }
    }

    just_vm_push(vm, JUST_OBJ(out));
    vm->heap.gc_suppress_depth--;
    return 1;
}

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_init(StrBuf* sb) {
    sb->data = nullptr;
    sb->len = 0;
    sb->cap = 0;
}

static void sb_free(StrBuf* sb) {
    free(sb->data);
    sb->data = nullptr;
    sb->len = 0;
    sb->cap = 0;
}

static bool sb_append_n(StrBuf* sb, const char* s, size_t n) {
    if (sb->len + n + 1 > sb->cap) {
        size_t new_cap = sb->cap < 64 ? 64 : sb->cap;
        while (new_cap < sb->len + n + 1) {
            new_cap *= 2;
        }
        char* next = (char*)realloc(sb->data, new_cap);
        if (next == nullptr) return false;
        sb->data = next;
        sb->cap = new_cap;
    }
    if (n > 0) {
        memcpy(sb->data + sb->len, s, n);
        sb->len += n;
    }
    sb->data[sb->len] = '\0';
    return true;
}

static bool sb_append_char(StrBuf* sb, char c) {
    return sb_append_n(sb, &c, 1);
}

static int str_replace(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 3 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1]) || !JUST_IS_STRING(argv[2])) {
        just_vm_runtime_error(vm, "string.replace expects (string, old, new [, max]).");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    JustObjString* old_s = JUST_AS_STRING(argv[1]);
    JustObjString* new_s = JUST_AS_STRING(argv[2]);
    ptrdiff_t max_rep = -1;
    if (argc >= 4 && !JUST_IS_NIL(argv[3])) {
        if (!JUST_IS_NUMBER(argv[3])) {
            just_vm_runtime_error(vm, "string.replace: max count must be a number.");
            return -1;
        }
        max_rep = (ptrdiff_t)JUST_AS_NUMBER(argv[3]);
    }
    if (old_s->length == 0 || max_rep == 0) {
        just_vm_push(vm, argv[0]);
        return 1;
    }

    StrBuf sb;
    sb_init(&sb);
    size_t pos = 0;
    ptrdiff_t replaced = 0;
    while (pos < s->length) {
        if ((max_rep < 0 || replaced < max_rep) &&
            pos + old_s->length <= s->length &&
            memcmp(s->chars + pos, old_s->chars, old_s->length) == 0) {
            (void)sb_append_n(&sb, new_s->chars, new_s->length);
            pos += old_s->length;
            replaced++;
        } else {
            (void)sb_append_char(&sb, s->chars[pos++]);
        }
    }

    JustObjString* res = just_string_copy(&vm->heap, sb.data != nullptr ? sb.data : "", sb.len);
    sb_free(&sb);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int str_find(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "string.find expects (string, needle [, from]).");
        return -1;
    }
    JustObjString* hay = JUST_AS_STRING(argv[0]);
    JustObjString* ndl = JUST_AS_STRING(argv[1]);
    ptrdiff_t len = (ptrdiff_t)hay->length;
    ptrdiff_t from = 0;
    if (argc >= 3 && !JUST_IS_NIL(argv[2])) {
        if (!JUST_IS_NUMBER(argv[2])) {
            just_vm_runtime_error(vm, "string.find: 'from' must be a number.");
            return -1;
        }
        from = (ptrdiff_t)JUST_AS_NUMBER(argv[2]);
        if (from < 0) from += len;
        if (from < 0) from = 0;
    }
    if (ndl->length == 0) {
        if (from <= len) {
            just_vm_push(vm, JUST_NUMBER((double)from));
        } else {
            just_vm_push(vm, JUST_NIL());
        }
        return 1;
    }
    if (from >= 0 && (size_t)from + ndl->length <= hay->length) {
        for (size_t i = (size_t)from; i + ndl->length <= hay->length; i++) {
            if (memcmp(hay->chars + i, ndl->chars, ndl->length) == 0) {
                just_vm_push(vm, JUST_NUMBER((double)i));
                return 1;
            }
        }
    }
    just_vm_push(vm, JUST_NIL());
    return 1;
}

static int str_repeat(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_NUMBER(argv[1])) {
        just_vm_runtime_error(vm, "string.repeat expects (string, count).");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    ptrdiff_t count = (ptrdiff_t)JUST_AS_NUMBER(argv[1]);
    if (count <= 0 || s->length == 0) {
        just_vm_push(vm, JUST_OBJ(just_string_copy(&vm->heap, "", 0)));
        return 1;
    }
    size_t ucount = (size_t)count;
    if (s->length > (64u * 1024u * 1024u) / ucount) {
        just_vm_runtime_error(vm, "string.repeat: resulting string exceeds 64MB safety limit.");
        return -1;
    }
    size_t total = s->length * ucount;
    if (!just_vm_check_string_cap(vm, total)) {
        return -1;
    }
    char* buf = JUST_ALLOCATE(&vm->heap, char, total + 1);
    for (size_t i = 0; i < ucount; i++) {
        memcpy(buf + i * s->length, s->chars, s->length);
    }
    buf[total] = '\0';
    JustObjString* res = just_string_copy(&vm->heap, buf, total);
    JUST_FREE_ARRAY(&vm->heap, char, buf, total + 1);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int str_reverse(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "string.reverse expects a string.");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    char* buf = JUST_ALLOCATE(&vm->heap, char, s->length + 1);
    for (size_t i = 0; i < s->length; i++) {
        buf[i] = s->chars[s->length - 1 - i];
    }
    buf[s->length] = '\0';
    JustObjString* res = just_string_copy(&vm->heap, buf, s->length);
    JUST_FREE_ARRAY(&vm->heap, char, buf, s->length + 1);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int str_byte(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "string.byte expects (string [, idx]).");
        return -1;
    }
    JustObjString* s = JUST_AS_STRING(argv[0]);
    ptrdiff_t idx = 0;
    if (argc >= 2 && !JUST_IS_NIL(argv[1])) {
        if (!JUST_IS_NUMBER(argv[1])) {
            just_vm_runtime_error(vm, "string.byte: index must be a number.");
            return -1;
        }
        idx = (ptrdiff_t)JUST_AS_NUMBER(argv[1]);
    }
    if (idx < 0) idx += (ptrdiff_t)s->length;
    if (idx < 0 || (size_t)idx >= s->length) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    just_vm_push(vm, JUST_NUMBER((double)(unsigned char)s->chars[idx]));
    return 1;
}

static int str_char(JustVM* vm, int argc, JustValue* argv) {
    char* buf = JUST_ALLOCATE(&vm->heap, char, (size_t)argc + 1);
    for (int i = 0; i < argc; i++) {
        if (!JUST_IS_NUMBER(argv[i])) {
            JUST_FREE_ARRAY(&vm->heap, char, buf, (size_t)argc + 1);
            just_vm_runtime_error(vm, "string.char expects byte numbers (0..255).");
            return -1;
        }
        double v = JUST_AS_NUMBER(argv[i]);
        if (v < 0.0 || v > 255.0) {
            JUST_FREE_ARRAY(&vm->heap, char, buf, (size_t)argc + 1);
            just_vm_runtime_error(vm, "string.char: byte value out of range (0..255).");
            return -1;
        }
        buf[i] = (char)(unsigned char)v;
    }
    buf[argc] = '\0';
    JustObjString* res = just_string_copy(&vm->heap, buf, (size_t)argc);
    JUST_FREE_ARRAY(&vm->heap, char, buf, (size_t)argc + 1);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int str_format(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "string.format expects a format string.");
        return -1;
    }
    JustObjString* fmt = JUST_AS_STRING(argv[0]);
    const char* p = fmt->chars;
    const char* end = fmt->chars + fmt->length;
    int arg_i = 1;

    StrBuf sb;
    sb_init(&sb);

    while (p < end) {
        if (*p != '%') {
            (void)sb_append_char(&sb, *p++);
            continue;
        }
        p++; // skip '%'
        if (p < end && *p == '%') {
            (void)sb_append_char(&sb, '%');
            p++;
            continue;
        }
        if (arg_i >= argc) {
            sb_free(&sb);
            just_vm_runtime_error(vm, "string.format: missing argument #%d.", arg_i);
            return -1;
        }

        // Parse safe subset of printf flags/width/precision into spec_buf.
        char spec[32];
        size_t slen = 0;
        spec[slen++] = '%';
        while (p < end && (*p == '-' || *p == '+' || *p == ' ' || *p == '0' || *p == '#')) {
            if (slen + 4 < sizeof(spec)) spec[slen++] = *p;
            p++;
        }
        while (p < end && isdigit((unsigned char)*p)) {
            if (slen + 4 < sizeof(spec)) spec[slen++] = *p;
            p++;
        }
        if (p < end && *p == '.') {
            if (slen + 4 < sizeof(spec)) spec[slen++] = *p;
            p++;
            while (p < end && isdigit((unsigned char)*p)) {
                if (slen + 4 < sizeof(spec)) spec[slen++] = *p;
                p++;
            }
        }
        if (p >= end) {
            sb_free(&sb);
            just_vm_runtime_error(vm, "string.format: incomplete format specifier.");
            return -1;
        }

        char conv = *p++;
        JustValue val = argv[arg_i++];
        char num_buf[256];

        switch (conv) {
            case 's': {
                JustObjString* s = just_vm_tostring(vm, val);
                if (s == nullptr) {
                    sb_free(&sb);
                    return -1;
                }
                if (slen == 1) {
                    (void)sb_append_n(&sb, s->chars, s->length);
                } else {
                    spec[slen++] = 's';
                    spec[slen] = '\0';
                    int needed = snprintf(nullptr, 0, spec, s->chars);
                    if (needed > 0) {
                        char* tmp = (char*)malloc((size_t)needed + 1);
                        if (tmp != nullptr) {
                            snprintf(tmp, (size_t)needed + 1, spec, s->chars);
                            (void)sb_append_n(&sb, tmp, (size_t)needed);
                            free(tmp);
                        }
                    }
                }
                break;
            }
            case 'q': {
                JustObjString* s = just_vm_tostring(vm, val);
                if (s == nullptr) {
                    sb_free(&sb);
                    return -1;
                }
                (void)sb_append_char(&sb, '"');
                for (size_t i = 0; i < s->length; i++) {
                    char ch = s->chars[i];
                    if (ch == '"' || ch == '\\') {
                        (void)sb_append_char(&sb, '\\');
                        (void)sb_append_char(&sb, ch);
                    } else if (ch == '\n') {
                        (void)sb_append_n(&sb, "\\n", 2);
                    } else if (ch == '\r') {
                        (void)sb_append_n(&sb, "\\r", 2);
                    } else if (ch == '\t') {
                        (void)sb_append_n(&sb, "\\t", 2);
                    } else {
                        (void)sb_append_char(&sb, ch);
                    }
                }
                (void)sb_append_char(&sb, '"');
                break;
            }
            case 'd':
            case 'i': {
                if (!JUST_IS_NUMBER(val)) {
                    sb_free(&sb);
                    just_vm_runtime_error(vm, "string.format: %%%c expects a number.", conv);
                    return -1;
                }
                spec[slen++] = 'l';
                spec[slen++] = 'l';
                spec[slen++] = conv;
                spec[slen] = '\0';
                int n = snprintf(num_buf, sizeof(num_buf), spec, (long long)JUST_AS_NUMBER(val));
                if (n > 0) (void)sb_append_n(&sb, num_buf, (size_t)n < sizeof(num_buf) ? (size_t)n : sizeof(num_buf) - 1);
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o': {
                if (!JUST_IS_NUMBER(val)) {
                    sb_free(&sb);
                    just_vm_runtime_error(vm, "string.format: %%%c expects a number.", conv);
                    return -1;
                }
                spec[slen++] = 'l';
                spec[slen++] = 'l';
                spec[slen++] = conv;
                spec[slen] = '\0';
                unsigned long long uv = (unsigned long long)(long long)JUST_AS_NUMBER(val);
                int n = snprintf(num_buf, sizeof(num_buf), spec, uv);
                if (n > 0) (void)sb_append_n(&sb, num_buf, (size_t)n < sizeof(num_buf) ? (size_t)n : sizeof(num_buf) - 1);
                break;
            }
            case 'f':
            case 'e':
            case 'E':
            case 'g':
            case 'G': {
                if (!JUST_IS_NUMBER(val)) {
                    sb_free(&sb);
                    just_vm_runtime_error(vm, "string.format: %%%c expects a number.", conv);
                    return -1;
                }
                spec[slen++] = conv;
                spec[slen] = '\0';
                int n = snprintf(num_buf, sizeof(num_buf), spec, JUST_AS_NUMBER(val));
                if (n > 0) (void)sb_append_n(&sb, num_buf, (size_t)n < sizeof(num_buf) ? (size_t)n : sizeof(num_buf) - 1);
                break;
            }
            case 'c': {
                if (!JUST_IS_NUMBER(val)) {
                    sb_free(&sb);
                    just_vm_runtime_error(vm, "string.format: %%c expects a number.");
                    return -1;
                }
                (void)sb_append_char(&sb, (char)(unsigned char)JUST_AS_NUMBER(val));
                break;
            }
            default:
                sb_free(&sb);
                just_vm_runtime_error(vm, "string.format: invalid format specifier '%%%c'.", conv);
                return -1;
        }
    }

    JustObjString* res = just_string_copy(&vm->heap, sb.data != nullptr ? sb.data : "", sb.len);
    sb_free(&sb);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

JustObjTable* just_build_std_string(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, t, "len", str_len);
    just_stdlib_set_fn(vm, t, "upper", str_upper);
    just_stdlib_set_fn(vm, t, "lower", str_lower);
    just_stdlib_set_fn(vm, t, "sub", str_sub);
    just_stdlib_set_fn(vm, t, "contains", str_contains);
    just_stdlib_set_fn(vm, t, "starts_with", str_starts_with);
    just_stdlib_set_fn(vm, t, "ends_with", str_ends_with);
    just_stdlib_set_fn(vm, t, "trim", str_trim);
    just_stdlib_set_fn(vm, t, "split", str_split);
    just_stdlib_set_fn(vm, t, "replace", str_replace);
    just_stdlib_set_fn(vm, t, "find", str_find);
    just_stdlib_set_fn(vm, t, "repeat", str_repeat);
    just_stdlib_set_fn(vm, t, "reverse", str_reverse);
    just_stdlib_set_fn(vm, t, "byte", str_byte);
    just_stdlib_set_fn(vm, t, "char", str_char);
    just_stdlib_set_fn(vm, t, "format", str_format);
    just_table_make_readonly(t);
    return t;
}
