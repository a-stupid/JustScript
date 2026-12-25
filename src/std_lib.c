#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "std_lib.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static void set_table_fn(JustVM* vm, JustObjTable* tbl, const char* name, JustNativeFn fn) {
    JustObjString* k = just_string_from_cstr(&vm->heap, name);
    JustObjNative* n = just_native_new(&vm->heap, fn, k);
    (void)just_table_rawset(&vm->heap, tbl, JUST_OBJ(k), JUST_OBJ(n));
}

static void set_table_num(JustVM* vm, JustObjTable* tbl, const char* name, double val) {
    JustObjString* k = just_string_from_cstr(&vm->heap, name);
    (void)just_table_rawset(&vm->heap, tbl, JUST_OBJ(k), JUST_NUMBER(val));
}

// --- std/math ---

static int math_sqrt(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.sqrt expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(sqrt(JUST_AS_NUMBER(argv[0]))));
    return 1;
}

static int math_abs(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.abs expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(fabs(JUST_AS_NUMBER(argv[0]))));
    return 1;
}

static int math_floor(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.floor expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(floor(JUST_AS_NUMBER(argv[0]))));
    return 1;
}

static int math_ceil(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.ceil expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(ceil(JUST_AS_NUMBER(argv[0]))));
    return 1;
}

static int math_round(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.round expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(round(JUST_AS_NUMBER(argv[0]))));
    return 1;
}

static int math_sin(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.sin expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(sin(JUST_AS_NUMBER(argv[0]))));
    return 1;
}

static int math_cos(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.cos expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(cos(JUST_AS_NUMBER(argv[0]))));
    return 1;
}

static int math_pow(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_NUMBER(argv[0]) || !JUST_IS_NUMBER(argv[1])) {
        just_vm_runtime_error(vm, "math.pow expects (number, number).");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(pow(JUST_AS_NUMBER(argv[0]), JUST_AS_NUMBER(argv[1]))));
    return 1;
}

static int math_min(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.min expects at least one number.");
        return -1;
    }
    double m = JUST_AS_NUMBER(argv[0]);
    for (int i = 1; i < argc; i++) {
        if (!JUST_IS_NUMBER(argv[i])) {
            just_vm_runtime_error(vm, "math.min expects numbers.");
            return -1;
        }
        double v = JUST_AS_NUMBER(argv[i]);
        if (v < m) m = v;
    }
    just_vm_push(vm, JUST_NUMBER(m));
    return 1;
}

static int math_max(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.max expects at least one number.");
        return -1;
    }
    double m = JUST_AS_NUMBER(argv[0]);
    for (int i = 1; i < argc; i++) {
        if (!JUST_IS_NUMBER(argv[i])) {
            just_vm_runtime_error(vm, "math.max expects numbers.");
            return -1;
        }
        double v = JUST_AS_NUMBER(argv[i]);
        if (v > m) m = v;
    }
    just_vm_push(vm, JUST_NUMBER(m));
    return 1;
}

static int math_clamp(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 3 || !JUST_IS_NUMBER(argv[0]) || !JUST_IS_NUMBER(argv[1]) || !JUST_IS_NUMBER(argv[2])) {
        just_vm_runtime_error(vm, "math.clamp expects (val, lo, hi).");
        return -1;
    }
    double v = JUST_AS_NUMBER(argv[0]);
    double lo = JUST_AS_NUMBER(argv[1]);
    double hi = JUST_AS_NUMBER(argv[2]);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    just_vm_push(vm, JUST_NUMBER(v));
    return 1;
}

static JustObjTable* build_std_math(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    set_table_num(vm, t, "PI", 3.14159265358979323846);
    set_table_fn(vm, t, "sqrt", math_sqrt);
    set_table_fn(vm, t, "abs", math_abs);
    set_table_fn(vm, t, "floor", math_floor);
    set_table_fn(vm, t, "ceil", math_ceil);
    set_table_fn(vm, t, "round", math_round);
    set_table_fn(vm, t, "sin", math_sin);
    set_table_fn(vm, t, "cos", math_cos);
    set_table_fn(vm, t, "pow", math_pow);
    set_table_fn(vm, t, "min", math_min);
    set_table_fn(vm, t, "max", math_max);
    set_table_fn(vm, t, "clamp", math_clamp);
    just_table_make_readonly(t);
    return t;
}

// --- std/string ---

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
    bool found = strstr(JUST_AS_CSTRING(argv[0]), JUST_AS_CSTRING(argv[1])) != nullptr;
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

static JustObjTable* build_std_string(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    set_table_fn(vm, t, "len", str_len);
    set_table_fn(vm, t, "upper", str_upper);
    set_table_fn(vm, t, "lower", str_lower);
    set_table_fn(vm, t, "sub", str_sub);
    set_table_fn(vm, t, "contains", str_contains);
    set_table_fn(vm, t, "starts_with", str_starts_with);
    set_table_fn(vm, t, "ends_with", str_ends_with);
    set_table_fn(vm, t, "trim", str_trim);
    just_table_make_readonly(t);
    return t;
}

// --- std/table ---

static double table_array_len(const JustObjTable* tbl) {
    double n = 0.0;
    JustValue dummy = JUST_NIL();
    while (just_table_rawget(tbl, JUST_NUMBER(n), &dummy)) {
        n += 1.0;
    }
    return n;
}

static int tbl_len(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.len expects a table.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(table_array_len(JUST_AS_TABLE(argv[0]))));
    return 1;
}

static int tbl_insert(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.insert expects (table, value).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    if (tbl->is_readonly) {
        just_vm_runtime_error(vm, "table.insert: cannot modify readonly table.");
        return -1;
    }
    double n = table_array_len(tbl);
    (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER(n), argv[1]);
    return 0;
}

static int tbl_remove(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.remove expects (table).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    if (tbl->is_readonly) {
        just_vm_runtime_error(vm, "table.remove: cannot modify readonly table.");
        return -1;
    }
    double n = table_array_len(tbl);
    if (n <= 0.0) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustValue last = JUST_NIL();
    (void)just_table_rawget(tbl, JUST_NUMBER(n - 1.0), &last);
    (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER(n - 1.0), JUST_NIL());
    just_vm_push(vm, last);
    return 1;
}

static int tbl_keys(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.keys expects a table.");
        return -1;
    }
    JustObjTable* src = JUST_AS_TABLE(argv[0]);
    vm->heap.gc_suppress_depth++;
    JustObjTable* out = just_table_new(&vm->heap);
    double idx = 0.0;
    for (size_t i = 0; i < src->entries.capacity; i++) {
        JustTableEntry* e = &src->entries.entries[i];
        if (!JUST_IS_NIL(e->key)) {
            (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(idx), e->key);
            idx += 1.0;
        }
    }
    just_vm_push(vm, JUST_OBJ(out));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static int tbl_clone(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.clone expects a table.");
        return -1;
    }
    JustObjTable* src = JUST_AS_TABLE(argv[0]);
    vm->heap.gc_suppress_depth++;
    JustObjTable* out = just_table_new(&vm->heap);
    out->metatable = src->metatable;
    for (size_t i = 0; i < src->entries.capacity; i++) {
        JustTableEntry* e = &src->entries.entries[i];
        if (!JUST_IS_NIL(e->key)) {
            (void)just_table_rawset(&vm->heap, out, e->key, e->value);
        }
    }
    just_vm_push(vm, JUST_OBJ(out));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static JustObjTable* build_std_table(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    set_table_fn(vm, t, "len", tbl_len);
    set_table_fn(vm, t, "insert", tbl_insert);
    set_table_fn(vm, t, "remove", tbl_remove);
    set_table_fn(vm, t, "keys", tbl_keys);
    set_table_fn(vm, t, "clone", tbl_clone);
    just_table_make_readonly(t);
    return t;
}

// --- std/io ---

static bool path_is_file(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static char* read_file_to_heap_cstr(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (f == nullptr) {
        return nullptr;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < 0) {
        fclose(f);
        return nullptr;
    }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (buf == nullptr) {
        fclose(f);
        return nullptr;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    buf[n] = '\0';
    fclose(f);
    if (out_len != nullptr) *out_len = n;
    return buf;
}

static int io_file_exists(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "io.file_exists expects a path string.");
        return -1;
    }
    just_vm_push(vm, JUST_BOOL(path_is_file(JUST_AS_CSTRING(argv[0]))));
    return 1;
}

static int io_read_file(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "io.read_file expects a path string.");
        return -1;
    }
    size_t len = 0;
    char* content = read_file_to_heap_cstr(JUST_AS_CSTRING(argv[0]), &len);
    if (content == nullptr) {
        just_vm_runtime_error(vm, "io.read_file: cannot open '%s'.", JUST_AS_CSTRING(argv[0]));
        return -1;
    }
    JustObjString* s = just_string_copy(&vm->heap, content, len);
    free(content);
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int io_write_file(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "io.write_file expects (path, content).");
        return -1;
    }
    FILE* f = fopen(JUST_AS_CSTRING(argv[0]), "wb");
    if (f == nullptr) {
        just_vm_runtime_error(vm, "io.write_file: cannot write '%s'.", JUST_AS_CSTRING(argv[0]));
        return -1;
    }
    JustObjString* content = JUST_AS_STRING(argv[1]);
    fwrite(content->chars, 1, content->length, f);
    fclose(f);
    just_vm_push(vm, JUST_BOOL(true));
    return 1;
}

static JustObjTable* build_std_io(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    set_table_fn(vm, t, "file_exists", io_file_exists);
    set_table_fn(vm, t, "read_file", io_read_file);
    set_table_fn(vm, t, "write_file", io_write_file);
    just_table_make_readonly(t);
    return t;
}

// --- std/os ---

static int os_clock(JustVM* vm, [[maybe_unused]] int argc, [[maybe_unused]] JustValue* argv) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    double secs = (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
    just_vm_push(vm, JUST_NUMBER(secs));
    return 1;
}

static int os_getenv(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "os.getenv expects a string.");
        return -1;
    }
    const char* val = getenv(JUST_AS_CSTRING(argv[0]));
    if (val == nullptr) {
        just_vm_push(vm, JUST_NIL());
    } else {
        just_vm_push(vm, JUST_OBJ(just_string_from_cstr(&vm->heap, val)));
    }
    return 1;
}

static JustObjTable* build_std_os(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    set_table_fn(vm, t, "clock", os_clock);
    set_table_fn(vm, t, "getenv", os_getenv);
    just_table_make_readonly(t);
    return t;
}

// --- Module Path Resolution & require() ---

static void extract_dirname(const char* filepath, char* out_dir, size_t out_size) {
    const char* slash = strrchr(filepath, '/');
    if (slash == nullptr) {
        snprintf(out_dir, out_size, ".");
        return;
    }
    size_t len = (size_t)(slash - filepath);
    if (len == 0) {
        snprintf(out_dir, out_size, "/");
        return;
    }
    if (len >= out_size) len = out_size - 1;
    memcpy(out_dir, filepath, len);
    out_dir[len] = '\0';
}

static bool has_suffix(const char* s, const char* suf) {
    size_t slen = strlen(s);
    size_t ulen = strlen(suf);
    return slen >= ulen && memcmp(s + slen - ulen, suf, ulen) == 0;
}

static bool resolve_file_candidate(const char* base_dir, const char* rel, char* out_path, size_t out_size) {
    if (has_suffix(rel, ".jus")) {
        snprintf(out_path, out_size, "%s/%s", base_dir, rel);
        return path_is_file(out_path);
    }
    // 1. Try <base>/<rel>.jus
    snprintf(out_path, out_size, "%s/%s.jus", base_dir, rel);
    if (path_is_file(out_path)) {
        return true;
    }
    // 2. Try <base>/<rel>/init.jus
    snprintf(out_path, out_size, "%s/%s/init.jus", base_dir, rel);
    return path_is_file(out_path);
}

static bool load_std_module(JustVM* vm, const char* subname, JustValue* out_export) {
    vm->heap.gc_suppress_depth++;
    JustObjString* cache_key = just_string_from_cstr(&vm->heap, subname);
    if (just_table_rawget(vm->modules, JUST_OBJ(cache_key), out_export)) {
        vm->heap.gc_suppress_depth--;
        return true;
    }

    JustObjTable* mod = nullptr;
    if (strcmp(subname, "std/math") == 0) {
        mod = build_std_math(vm);
    } else if (strcmp(subname, "std/string") == 0) {
        mod = build_std_string(vm);
    } else if (strcmp(subname, "std/table") == 0) {
        mod = build_std_table(vm);
    } else if (strcmp(subname, "std/io") == 0) {
        mod = build_std_io(vm);
    } else if (strcmp(subname, "std/os") == 0) {
        mod = build_std_os(vm);
    }

    if (mod == nullptr) {
        vm->heap.gc_suppress_depth--;
        just_vm_runtime_error(vm, "Unknown standard library '%s'.", subname);
        return false;
    }

    *out_export = JUST_OBJ(mod);
    (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), *out_export);
    vm->heap.gc_suppress_depth--;
    return true;
}

bool just_stdlib_require(JustVM* vm, const char* specifier, JustValue* out_export) {
    // 1. Standard library: `std/...`
    if (strncmp(specifier, "std/", 4) == 0) {
        return load_std_module(vm, specifier, out_export);
    }

    const char* root = (vm->project_root != nullptr) ? vm->project_root->chars : ".";
    char candidate[PATH_MAX];
    bool found = false;

    // 2. Self folder module: `self/...` -> MUST have `init.jus` inside the folder!
    if (strncmp(specifier, "self/", 5) == 0) {
        const char* sub = specifier + 5;
        snprintf(candidate, sizeof(candidate), "%s/%s/init.jus", root, sub);
        if (!path_is_file(candidate)) {
            just_vm_runtime_error(vm, "require('%s'): expected '%s/init.jus' to exist.", specifier, sub);
            return false;
        }
        found = true;
    }
    // 3. Relative path: `./...` or `../...`
    else if (strncmp(specifier, "./", 2) == 0 || strncmp(specifier, "../", 3) == 0) {
        const char* caller_dir = root;
        JustObjThread* t = vm->current_thread;
        if (t != nullptr && t->frame_count > 0) {
            JustObjClosure* cl = t->frames[t->frame_count - 1].closure;
            if (cl != nullptr && cl->module_dir != nullptr) {
                caller_dir = cl->module_dir->chars;
            }
        }
        found = resolve_file_candidate(caller_dir, specifier, candidate, sizeof(candidate));
    }
    // 4. Bare package name (e.g. `require("json")`, `require("http/client")`)
    else {
        char pkg_dir[PATH_MAX];
        snprintf(pkg_dir, sizeof(pkg_dir), "%s/packages", root);
        found = resolve_file_candidate(pkg_dir, specifier, candidate, sizeof(candidate));
    }

    if (!found) {
        just_vm_runtime_error(vm, "Module not found: '%s'.", specifier);
        return false;
    }

    char canonical[PATH_MAX];
    const char* cache_path = realpath(candidate, canonical) != nullptr ? canonical : candidate;

    JustObjString* cache_key = just_string_from_cstr(&vm->heap, cache_path);
    just_vm_gc_push_root(vm, JUST_OBJ(cache_key));

    JustValue cached = JUST_NIL();
    if (just_table_rawget(vm->modules, JUST_OBJ(cache_key), &cached)) {
        just_vm_gc_pop_roots(vm, 1);
        if (JUST_IS_TABLE(cached) && JUST_AS_TABLE(cached) == vm->loading_sentinel) {
            just_vm_runtime_error(vm, "Circular require detected for '%s'.", specifier);
            return false;
        }
        *out_export = cached;
        return true;
    }

    // Mark as currently loading for circular require detection.
    (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), JUST_OBJ(vm->loading_sentinel));

    char* source = read_file_to_heap_cstr(cache_path, nullptr);
    if (source == nullptr) {
        (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), JUST_NIL());
        just_vm_gc_pop_roots(vm, 1);
        just_vm_runtime_error(vm, "Failed to read module '%s'.", cache_path);
        return false;
    }

    char mod_dir[PATH_MAX];
    extract_dirname(cache_path, mod_dir, sizeof(mod_dir));

    JustValue exported = JUST_NIL();
    bool ok = just_vm_run_module_source(vm, source, mod_dir, &exported);
    free(source);

    if (!ok) {
        // Clear loading sentinel on failure so subsequent requires don't see a stale cycle.
        (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), JUST_NIL());
        just_vm_gc_pop_roots(vm, 1);
        return false;
    }

    vm->heap.gc_suppress_depth++;
    (void)just_table_map_set_keep_nil(&vm->heap, &vm->modules->entries, JUST_OBJ(cache_key), exported);
    vm->heap.gc_suppress_depth--;
    just_vm_gc_pop_roots(vm, 1);
    *out_export = exported;
    return true;
}
