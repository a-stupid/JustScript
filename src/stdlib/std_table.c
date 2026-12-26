#include "stdlib_internal.h"

#include <stdlib.h>
#include <string.h>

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
        just_vm_runtime_error(vm, "table.insert expects (table, value [, pos]).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    if (tbl->is_readonly) {
        just_vm_runtime_error(vm, "table.insert: cannot modify readonly table.");
        return -1;
    }
    size_t n = (size_t)table_array_len(tbl);
    if (argc == 2 || JUST_IS_NIL(argv[2])) {
        (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER((double)n), argv[1]);
        return 0;
    }
    if (!JUST_IS_NUMBER(argv[2])) {
        just_vm_runtime_error(vm, "table.insert: position must be a number.");
        return -1;
    }
    ptrdiff_t pos = (ptrdiff_t)JUST_AS_NUMBER(argv[2]);
    if (pos < 0 || (size_t)pos > n) {
        just_vm_runtime_error(vm, "table.insert: position out of bounds.");
        return -1;
    }
    for (size_t i = n; i > (size_t)pos; i--) {
        JustValue v = JUST_NIL();
        (void)just_table_rawget(tbl, JUST_NUMBER((double)(i - 1)), &v);
        (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER((double)i), v);
    }
    (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER((double)pos), argv[1]);
    return 0;
}

static int tbl_remove(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.remove expects (table [, pos]).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    if (tbl->is_readonly) {
        just_vm_runtime_error(vm, "table.remove: cannot modify readonly table.");
        return -1;
    }
    size_t n = (size_t)table_array_len(tbl);
    if (n == 0) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    size_t pos = n - 1;
    if (argc >= 2 && !JUST_IS_NIL(argv[1])) {
        if (!JUST_IS_NUMBER(argv[1])) {
            just_vm_runtime_error(vm, "table.remove: position must be a number.");
            return -1;
        }
        ptrdiff_t p = (ptrdiff_t)JUST_AS_NUMBER(argv[1]);
        if (p < 0 || (size_t)p >= n) {
            just_vm_push(vm, JUST_NIL());
            return 1;
        }
        pos = (size_t)p;
    }

    JustValue removed = JUST_NIL();
    (void)just_table_rawget(tbl, JUST_NUMBER((double)pos), &removed);
    for (size_t i = pos; i + 1 < n; i++) {
        JustValue next_v = JUST_NIL();
        (void)just_table_rawget(tbl, JUST_NUMBER((double)(i + 1)), &next_v);
        (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER((double)i), next_v);
    }
    (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER((double)(n - 1)), JUST_NIL());
    just_vm_push(vm, removed);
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
    for (size_t i = 0; i < src->array_capacity; i++) {
        if (!JUST_IS_NIL(src->array[i])) {
            (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(idx), JUST_NUMBER((double)i));
            idx += 1.0;
        }
    }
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

static int tbl_values(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.values expects a table.");
        return -1;
    }
    JustObjTable* src = JUST_AS_TABLE(argv[0]);
    vm->heap.gc_suppress_depth++;
    JustObjTable* out = just_table_new(&vm->heap);
    double idx = 0.0;
    for (size_t i = 0; i < src->array_capacity; i++) {
        if (!JUST_IS_NIL(src->array[i])) {
            (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(idx), src->array[i]);
            idx += 1.0;
        }
    }
    for (size_t i = 0; i < src->entries.capacity; i++) {
        JustTableEntry* e = &src->entries.entries[i];
        if (!JUST_IS_NIL(e->key)) {
            (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(idx), e->value);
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
    for (size_t i = 0; i < src->array_capacity; i++) {
        if (!JUST_IS_NIL(src->array[i])) {
            (void)just_table_rawset(&vm->heap, out, JUST_NUMBER((double)i), src->array[i]);
        }
    }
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

typedef struct {
    JustVM* vm;
    bool has_cmp;
    JustValue cmp;
    bool failed;
} SortCtx;

static bool sort_less(SortCtx* ctx, JustValue a, JustValue b) {
    if (ctx->failed) return false;
    if (ctx->has_cmp) {
        JustValue args[2] = { a, b };
        JustValue res = JUST_NIL();
        if (!just_vm_call_sync(ctx->vm, ctx->cmp, 2, args, &res)) {
            ctx->failed = true;
            return false;
        }
        return !just_value_is_falsy(res);
    }
    if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
        return JUST_AS_NUMBER(a) < JUST_AS_NUMBER(b);
    }
    if (JUST_IS_STRING(a) && JUST_IS_STRING(b)) {
        JustObjString* sa = JUST_AS_STRING(a);
        JustObjString* sb = JUST_AS_STRING(b);
        size_t min_len = sa->length < sb->length ? sa->length : sb->length;
        int c = memcmp(sa->chars, sb->chars, min_len);
        if (c != 0) return c < 0;
        return sa->length < sb->length;
    }
    JustObjString* ta = just_vm_typeof(ctx->vm, a);
    JustObjString* tb = just_vm_typeof(ctx->vm, b);
    just_vm_runtime_error(ctx->vm, "table.sort: cannot compare %s with %s.", ta->chars, tb->chars);
    ctx->failed = true;
    return false;
}

static void merge_sort(SortCtx* ctx, JustValue* arr, JustValue* tmp, size_t lo, size_t hi) {
    if (ctx->failed || hi - lo <= 1) return;
    size_t mid = lo + (hi - lo) / 2;
    merge_sort(ctx, arr, tmp, lo, mid);
    merge_sort(ctx, arr, tmp, mid, hi);
    if (ctx->failed) return;

    size_t i = lo;
    size_t j = mid;
    size_t k = lo;
    while (i < mid && j < hi) {
        if (sort_less(ctx, arr[j], arr[i])) {
            tmp[k++] = arr[j++];
        } else {
            tmp[k++] = arr[i++];
        }
        if (ctx->failed) return;
    }
    while (i < mid) tmp[k++] = arr[i++];
    while (j < hi)  tmp[k++] = arr[j++];
    memcpy(arr + lo, tmp + lo, sizeof(JustValue) * (hi - lo));
}

static int tbl_sort(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.sort expects (table [, comparator]).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    if (tbl->is_readonly) {
        just_vm_runtime_error(vm, "table.sort: cannot modify readonly table.");
        return -1;
    }
    size_t n = (size_t)table_array_len(tbl);
    if (n <= 1) {
        just_vm_push(vm, argv[0]);
        return 1;
    }

    JustValue* arr = (JustValue*)malloc(sizeof(JustValue) * n);
    JustValue* tmp = (JustValue*)malloc(sizeof(JustValue) * n);
    if (arr == nullptr || tmp == nullptr) {
        free(arr);
        free(tmp);
        just_vm_runtime_error(vm, "table.sort: out of memory.");
        return -1;
    }

    for (size_t i = 0; i < n; i++) {
        arr[i] = JUST_NIL();
        (void)just_table_rawget(tbl, JUST_NUMBER((double)i), &arr[i]);
    }

    // All values remain referenced inside `tbl` on the VM stack throughout sorting,
    // so GC keeps every element alive even if custom `cmp` allocates.
    SortCtx ctx = {
        .vm = vm,
        .has_cmp = (argc >= 2 && !JUST_IS_NIL(argv[1])),
        .cmp = (argc >= 2) ? argv[1] : JUST_NIL(),
        .failed = false,
    };
    merge_sort(&ctx, arr, tmp, 0, n);

    if (ctx.failed) {
        free(arr);
        free(tmp);
        return -1;
    }

    for (size_t i = 0; i < n; i++) {
        (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER((double)i), arr[i]);
    }
    free(arr);
    free(tmp);
    just_vm_push(vm, argv[0]);
    return 1;
}

static int tbl_find(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.find expects (table, value [, from]).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    size_t n = (size_t)table_array_len(tbl);
    ptrdiff_t from = 0;
    if (argc >= 3 && !JUST_IS_NIL(argv[2])) {
        if (!JUST_IS_NUMBER(argv[2])) {
            just_vm_runtime_error(vm, "table.find: 'from' must be a number.");
            return -1;
        }
        from = (ptrdiff_t)JUST_AS_NUMBER(argv[2]);
        if (from < 0) from = 0;
    }
    for (size_t i = (size_t)from; i < n; i++) {
        JustValue v = JUST_NIL();
        if (just_table_rawget(tbl, JUST_NUMBER((double)i), &v) && just_values_equal(v, argv[1])) {
            just_vm_push(vm, JUST_NUMBER((double)i));
            return 1;
        }
    }
    just_vm_push(vm, JUST_NIL());
    return 1;
}

static int tbl_concat(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.concat expects (table [, sep [, from [, to]]]).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    const char* sep = "";
    size_t sep_len = 0;
    if (argc >= 2 && !JUST_IS_NIL(argv[1])) {
        if (!JUST_IS_STRING(argv[1])) {
            just_vm_runtime_error(vm, "table.concat: separator must be a string.");
            return -1;
        }
        sep = JUST_AS_CSTRING(argv[1]);
        sep_len = JUST_AS_STRING(argv[1])->length;
    }

    ptrdiff_t n = (ptrdiff_t)table_array_len(tbl);
    ptrdiff_t from = 0;
    ptrdiff_t to = n - 1;
    if (argc >= 3 && !JUST_IS_NIL(argv[2])) {
        if (!JUST_IS_NUMBER(argv[2])) {
            just_vm_runtime_error(vm, "table.concat: 'from' must be a number.");
            return -1;
        }
        from = (ptrdiff_t)JUST_AS_NUMBER(argv[2]);
    }
    if (argc >= 4 && !JUST_IS_NIL(argv[3])) {
        if (!JUST_IS_NUMBER(argv[3])) {
            just_vm_runtime_error(vm, "table.concat: 'to' must be a number.");
            return -1;
        }
        to = (ptrdiff_t)JUST_AS_NUMBER(argv[3]);
    }
    if (from < 0) from = 0;
    if (to >= n) to = n - 1;
    if (from > to || n == 0) {
        just_vm_push(vm, JUST_OBJ(just_string_copy(&vm->heap, "", 0)));
        return 1;
    }

    size_t cap = 64;
    size_t len = 0;
    char* buf = (char*)malloc(cap);
    if (buf == nullptr) {
        just_vm_runtime_error(vm, "table.concat: out of memory.");
        return -1;
    }

    for (ptrdiff_t i = from; i <= to; i++) {
        if (i > from && sep_len > 0) {
            if (len + sep_len + 1 > cap) {
                while (cap < len + sep_len + 1) cap *= 2;
                char* next = (char*)realloc(buf, cap);
                if (next == nullptr) { free(buf); return -1; }
                buf = next;
            }
            memcpy(buf + len, sep, sep_len);
            len += sep_len;
        }
        JustValue v = JUST_NIL();
        (void)just_table_rawget(tbl, JUST_NUMBER((double)i), &v);
        JustObjString* s = just_vm_tostring(vm, v);
        if (s == nullptr) {
            free(buf);
            return -1;
        }
        if (len + s->length + 1 > cap) {
            while (cap < len + s->length + 1) cap *= 2;
            char* next = (char*)realloc(buf, cap);
            if (next == nullptr) { free(buf); return -1; }
            buf = next;
        }
        if (s->length > 0) {
            memcpy(buf + len, s->chars, s->length);
            len += s->length;
        }
    }
    buf[len] = '\0';
    JustObjString* res = just_string_copy(&vm->heap, buf, len);
    free(buf);
    just_vm_push(vm, JUST_OBJ(res));
    return 1;
}

static int tbl_clear(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.clear expects a table.");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    if (tbl->is_readonly) {
        just_vm_runtime_error(vm, "table.clear: cannot modify readonly table.");
        return -1;
    }
    just_table_clear(tbl);
    return 0;
}

static int tbl_freeze(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.freeze expects a table.");
        return -1;
    }
    just_table_make_readonly(JUST_AS_TABLE(argv[0]));
    just_vm_push(vm, argv[0]);
    return 1;
}

static int tbl_isfrozen(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.isfrozen expects a table.");
        return -1;
    }
    just_vm_push(vm, JUST_BOOL(JUST_AS_TABLE(argv[0])->is_readonly));
    return 1;
}

static int tbl_pack(JustVM* vm, int argc, JustValue* argv) {
    vm->heap.gc_suppress_depth++;
    JustObjTable* out = just_table_new(&vm->heap);
    for (int i = 0; i < argc; i++) {
        (void)just_table_rawset(&vm->heap, out, JUST_NUMBER((double)i), argv[i]);
    }
    just_vm_push(vm, JUST_OBJ(out));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static int tbl_unpack(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_TABLE(argv[0])) {
        just_vm_runtime_error(vm, "table.unpack expects (table [, from [, to]]).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(argv[0]);
    ptrdiff_t n = (ptrdiff_t)table_array_len(tbl);
    ptrdiff_t from = 0;
    ptrdiff_t to = n - 1;
    if (argc >= 2 && !JUST_IS_NIL(argv[1])) {
        if (!JUST_IS_NUMBER(argv[1])) {
            just_vm_runtime_error(vm, "table.unpack: 'from' must be a number.");
            return -1;
        }
        from = (ptrdiff_t)JUST_AS_NUMBER(argv[1]);
    }
    if (argc >= 3 && !JUST_IS_NIL(argv[2])) {
        if (!JUST_IS_NUMBER(argv[2])) {
            just_vm_runtime_error(vm, "table.unpack: 'to' must be a number.");
            return -1;
        }
        to = (ptrdiff_t)JUST_AS_NUMBER(argv[2]);
    }
    if (from < 0) from = 0;
    if (to >= n) to = n - 1;
    if (from > to || n == 0) {
        return 0;
    }
    ptrdiff_t count = to - from + 1;
    if (count > 32) {
        just_vm_runtime_error(vm, "table.unpack: too many values to unpack (max 32).");
        return -1;
    }
    for (ptrdiff_t i = from; i <= to; i++) {
        JustValue v = JUST_NIL();
        (void)just_table_rawget(tbl, JUST_NUMBER((double)i), &v);
        just_vm_push(vm, v);
    }
    return (int)count;
}

JustObjTable* just_build_std_table(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, t, "len", tbl_len);
    just_stdlib_set_fn(vm, t, "insert", tbl_insert);
    just_stdlib_set_fn(vm, t, "remove", tbl_remove);
    just_stdlib_set_fn(vm, t, "keys", tbl_keys);
    just_stdlib_set_fn(vm, t, "values", tbl_values);
    just_stdlib_set_fn(vm, t, "clone", tbl_clone);
    just_stdlib_set_fn(vm, t, "sort", tbl_sort);
    just_stdlib_set_fn(vm, t, "find", tbl_find);
    just_stdlib_set_fn(vm, t, "concat", tbl_concat);
    just_stdlib_set_fn(vm, t, "clear", tbl_clear);
    just_stdlib_set_fn(vm, t, "freeze", tbl_freeze);
    just_stdlib_set_fn(vm, t, "isfrozen", tbl_isfrozen);
    just_stdlib_set_fn(vm, t, "pack", tbl_pack);
    just_stdlib_set_fn(vm, t, "unpack", tbl_unpack);
    just_table_make_readonly(t);
    return t;
}
