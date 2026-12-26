#include "vm_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "require.h"
#include "stdlib_internal.h"

static int native_print(JustVM* vm, int arg_count, JustValue* args) {
    if (vm->on_print != nullptr) {
        char stack_buf[1024];
        size_t pos = 0;
        for (int i = 0; i < arg_count; i++) {
            if (i > 0 && pos + 1 < sizeof(stack_buf)) {
                stack_buf[pos++] = '\t';
            }
            JustObjString* s = just_vm_tostring(vm, args[i]);
            if (s == nullptr) {
                return -1;
            }
            size_t avail = sizeof(stack_buf) - 1 - pos;
            size_t copy_n = s->length < avail ? s->length : avail;
            if (copy_n > 0) {
                memcpy(stack_buf + pos, s->chars, copy_n);
                pos += copy_n;
            }
        }
        stack_buf[pos] = '\0';
        vm->on_print(vm->host_userdata, stack_buf, pos);
        return 0;
    }

    for (int i = 0; i < arg_count; i++) {
        if (i > 0) {
            printf("\t");
        }
        JustObjString* s = just_vm_tostring(vm, args[i]);
        if (s == nullptr) {
            return -1;
        }
        printf("%s", s->chars);
    }
    printf("\n");
    return 0;
}

static int native_tostring(JustVM* vm, int arg_count, JustValue* args) {
    JustValue v = arg_count > 0 ? args[0] : JUST_NIL();
    JustObjString* s = just_vm_tostring(vm, v);
    if (s == nullptr) {
        return -1;
    }
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int digit_in_base(char c, int base) {
    int d = -1;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'z') d = 10 + (c - 'a');
    else if (c >= 'A' && c <= 'Z') d = 10 + (c - 'A');
    return (d >= 0 && d < base) ? d : -1;
}

static int native_tonumber(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    bool has_base = (arg_count >= 2 && !JUST_IS_NIL(args[1]));
    if (!has_base) {
        if (JUST_IS_NUMBER(args[0])) {
            just_vm_push(vm, args[0]);
            return 1;
        }
        if (!JUST_IS_STRING(args[0])) {
            just_vm_push(vm, JUST_NIL());
            return 1;
        }

        const char* s = JUST_AS_CSTRING(args[0]);
        const char* end = s + JUST_AS_STRING(args[0])->length;
        while (s < end && isspace((unsigned char)*s)) s++;
        while (end > s && isspace((unsigned char)end[-1])) end--;
        if (s == end) {
            just_vm_push(vm, JUST_NIL());
            return 1;
        }

        // Check for optional sign + 0x / 0b integer literals.
        const char* p = s;
        double sign = 1.0;
        if (*p == '+') {
            p++;
        } else if (*p == '-') {
            sign = -1.0;
            p++;
        }
        if (p + 2 <= end && p[0] == '0' && (p[1] == 'x' || p[1] == 'X' || p[1] == 'b' || p[1] == 'B')) {
            int base = (p[1] == 'x' || p[1] == 'X') ? 16 : 2;
            p += 2;
            if (p == end) {
                just_vm_push(vm, JUST_NIL());
                return 1;
            }
            double acc = 0.0;
            while (p < end) {
                int d = digit_in_base(*p++, base);
                if (d < 0) {
                    just_vm_push(vm, JUST_NIL());
                    return 1;
                }
                acc = acc * (double)base + (double)d;
            }
            just_vm_push(vm, JUST_NUMBER(sign * acc));
            return 1;
        }

        size_t trimmed_len = (size_t)(end - s);
        char stack_buf[128];
        char* tmp = stack_buf;
        if (trimmed_len >= sizeof(stack_buf)) {
            tmp = (char*)malloc(trimmed_len + 1);
            if (tmp == nullptr) {
                just_vm_push(vm, JUST_NIL());
                return 1;
            }
        }
        memcpy(tmp, s, trimmed_len);
        tmp[trimmed_len] = '\0';

        char* parse_end = nullptr;
        double val = strtod(tmp, &parse_end);
        bool ok = (parse_end == tmp + trimmed_len) && !isnan(val);
        if (tmp != stack_buf) {
            free(tmp);
        }
        just_vm_push(vm, ok ? JUST_NUMBER(val) : JUST_NIL());
        return 1;
    }

    if (!JUST_IS_NUMBER(args[1])) {
        just_vm_runtime_error(vm, "tonumber: base must be an integer between 2 and 36.");
        return -1;
    }
    double base_d = JUST_AS_NUMBER(args[1]);
    int base = (int)base_d;
    if ((double)base != base_d || base < 2 || base > 36) {
        just_vm_runtime_error(vm, "tonumber: base must be an integer between 2 and 36.");
        return -1;
    }
    if (!JUST_IS_STRING(args[0])) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    const char* s = JUST_AS_CSTRING(args[0]);
    const char* end = s + JUST_AS_STRING(args[0])->length;
    while (s < end && isspace((unsigned char)*s)) s++;
    while (end > s && isspace((unsigned char)end[-1])) end--;
    if (s == end) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    double sign = 1.0;
    if (*s == '+') {
        s++;
    } else if (*s == '-') {
        sign = -1.0;
        s++;
    }
    if (s == end) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    double acc = 0.0;
    while (s < end) {
        int d = digit_in_base(*s++, base);
        if (d < 0) {
            just_vm_push(vm, JUST_NIL());
            return 1;
        }
        acc = acc * (double)base + (double)d;
    }
    just_vm_push(vm, JUST_NUMBER(sign * acc));
    return 1;
}

static int native_type(JustVM* vm, int arg_count, JustValue* args) {
    JustValue v = arg_count > 0 ? args[0] : JUST_NIL();
    JustObjString* s = just_string_from_cstr(&vm->heap, just_value_type_name(v));
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int native_typeof(JustVM* vm, int arg_count, JustValue* args) {
    JustValue v = arg_count > 0 ? args[0] : JUST_NIL();
    JustObjString* s = just_vm_typeof(vm, v);
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int native_setmetatable(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 2 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "setmetatable expects (table, table|nil).");
        return -1;
    }
    if (!JUST_IS_TABLE(args[1]) && !JUST_IS_NIL(args[1])) {
        just_vm_runtime_error(vm, "setmetatable: second argument must be a table or nil.");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(args[0]);
    JustValue locked = JUST_NIL();
    if (just_vm_get_mm(vm, args[0], JUST_MM_METATABLE, &locked)) {
        just_vm_runtime_error(vm, "Cannot change a protected metatable.");
        return -1;
    }
    JustObjTable* mt = JUST_IS_TABLE(args[1]) ? JUST_AS_TABLE(args[1]) : nullptr;
    just_table_set_metatable(tbl, mt);
    just_vm_push(vm, args[0]);
    return 1;
}

static int native_getmetatable(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustObjTable* mt = nullptr;
    if (JUST_IS_TABLE(args[0])) {
        mt = just_table_get_metatable(JUST_AS_TABLE(args[0]));
    } else if (JUST_IS_USERDATA(args[0])) {
        mt = JUST_AS_USERDATA(args[0])->metatable;
    } else if (JUST_IS_STRING(args[0])) {
        mt = vm->string_mt;
    } else if (JUST_IS_NUMBER(args[0])) {
        mt = vm->number_mt;
    }
    if (mt == nullptr) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustValue hidden = JUST_NIL();
    JustObjString* k_mt = just_string_from_cstr(&vm->heap, "__metatable");
    if (just_table_rawget(mt, JUST_OBJ(k_mt), &hidden)) {
        just_vm_push(vm, hidden);
        return 1;
    }
    just_vm_push(vm, JUST_OBJ(mt));
    return 1;
}

static int native_rawget(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 2 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "rawget expects (table, key).");
        return -1;
    }
    JustValue out = JUST_NIL();
    (void)just_table_rawget(JUST_AS_TABLE(args[0]), args[1], &out);
    just_vm_push(vm, out);
    return 1;
}

static int native_rawset(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 3 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "rawset expects (table, key, value).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(args[0]);
    JustValue existing = JUST_NIL();
    if (!JUST_IS_NIL(args[2]) && !just_table_rawget(tbl, args[1], &existing)) {
        if (!just_vm_check_table_cap(vm, tbl)) {
            return -1;
        }
    }
    if (!just_table_rawset(&vm->heap, tbl, args[1], args[2])) {
        just_vm_runtime_error(vm, "Attempt to modify a readonly table via rawset.");
        return -1;
    }
    just_vm_push(vm, args[0]);
    return 1;
}

static int native_assert(JustVM* vm, int arg_count, JustValue* args) {
    JustValue cond = arg_count > 0 ? args[0] : JUST_NIL();
    if (just_value_is_falsy(cond)) {
        if (arg_count > 1) {
            JustObjString* msg = just_vm_tostring(vm, args[1]);
            just_vm_runtime_error(vm, "Assertion failed: %s", msg != nullptr ? msg->chars : "");
        } else {
            just_vm_runtime_error(vm, "Assertion failed.");
        }
        return -1;
    }
    just_vm_push(vm, cond);
    return 1;
}

static int native_rawequal(JustVM* vm, int arg_count, JustValue* args) {
    JustValue a = arg_count > 0 ? args[0] : JUST_NIL();
    JustValue b = arg_count > 1 ? args[1] : JUST_NIL();
    just_vm_push(vm, JUST_BOOL(just_values_equal(a, b)));
    return 1;
}

static int native_pairs_next(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustObjTable* state = JUST_AS_TABLE(args[0]);
    JustObjString* k_t = just_string_from_cstr(&vm->heap, "_t");
    JustObjString* k_i = just_string_from_cstr(&vm->heap, "_i");
    JustValue tv = JUST_NIL();
    JustValue iv = JUST_NIL();
    if (!just_table_rawget(state, JUST_OBJ(k_t), &tv) || !JUST_IS_TABLE(tv) ||
        !just_table_rawget(state, JUST_OBJ(k_i), &iv) || !JUST_IS_NUMBER(iv)) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    JustObjTable* target = JUST_AS_TABLE(tv);
    size_t idx = (size_t)JUST_AS_NUMBER(iv);
    while (idx < target->array_capacity) {
        size_t i = idx++;
        if (!JUST_IS_NIL(target->array[i])) {
            (void)just_table_rawset(&vm->heap, state, JUST_OBJ(k_i), JUST_NUMBER((double)idx));
            just_vm_push(vm, JUST_NUMBER((double)i));
            just_vm_push(vm, target->array[i]);
            return 2;
        }
    }
    size_t hash_idx = idx - target->array_capacity;
    while (hash_idx < target->entries.capacity) {
        JustTableEntry* e = &target->entries.entries[hash_idx++];
        if (!JUST_IS_NIL(e->key)) {
            (void)just_table_rawset(
                &vm->heap,
                state,
                JUST_OBJ(k_i),
                JUST_NUMBER((double)(target->array_capacity + hash_idx))
            );
            just_vm_push(vm, e->key);
            just_vm_push(vm, e->value);
            return 2;
        }
    }

    just_vm_push(vm, JUST_NIL());
    return 1;
}

static int native_ipairs_next(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustObjTable* state = JUST_AS_TABLE(args[0]);
    JustObjString* k_t = just_string_from_cstr(&vm->heap, "_t");
    JustObjString* k_i = just_string_from_cstr(&vm->heap, "_i");
    JustValue tv = JUST_NIL();
    JustValue iv = JUST_NIL();
    if (!just_table_rawget(state, JUST_OBJ(k_t), &tv) || !JUST_IS_TABLE(tv) ||
        !just_table_rawget(state, JUST_OBJ(k_i), &iv) || !JUST_IS_NUMBER(iv)) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    JustObjTable* target = JUST_AS_TABLE(tv);
    double idx = JUST_AS_NUMBER(iv);
    JustValue val = JUST_NIL();
    if (just_table_rawget(target, JUST_NUMBER(idx), &val)) {
        (void)just_table_rawset(&vm->heap, state, JUST_OBJ(k_i), JUST_NUMBER(idx + 1.0));
        just_vm_push(vm, JUST_NUMBER(idx));
        just_vm_push(vm, val);
        return 2;
    }

    just_vm_push(vm, JUST_NIL());
    return 1;
}

static int native_pairs(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "pairs expects a table.");
        return -1;
    }
    vm->heap.gc_suppress_depth++;
    JustObjTable* state = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_t")), args[0]);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_i")), JUST_NUMBER(0));
    just_table_set_metatable(state, vm->pairs_mt);
    just_vm_push(vm, JUST_OBJ(state));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static int native_ipairs(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "ipairs expects a table.");
        return -1;
    }
    vm->heap.gc_suppress_depth++;
    JustObjTable* state = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_t")), args[0]);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_i")), JUST_NUMBER(0));
    just_table_set_metatable(state, vm->ipairs_mt);
    just_vm_push(vm, JUST_OBJ(state));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static int native_collectgarbage(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count > 0 && JUST_IS_STRING(args[0]) && strcmp(JUST_AS_CSTRING(args[0]), "count") == 0) {
        just_vm_push(vm, JUST_NUMBER((double)vm->heap.bytes_allocated));
        return 1;
    }
    just_gc_collect(vm);
    just_vm_push(vm, JUST_NUMBER((double)vm->heap.bytes_allocated));
    return 1;
}

static int native_error(JustVM* vm, int arg_count, JustValue* args) {
    JustValue err = arg_count > 0 ? args[0] : JUST_OBJ(just_string_from_cstr(&vm->heap, "error"));
    vm->error_value = err;
    JustObjString* msg = just_vm_tostring(vm, err);
    just_vm_runtime_error(vm, "%s", msg != nullptr ? msg->chars : "error");
    return -1;
}

static int native_pcall(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1) {
        just_vm_runtime_error(vm, "pcall expects at least 1 argument (function).");
        return -1;
    }
    JustObjThread* t = vm->current_thread;
    size_t saved_frames = t->frame_count;
    size_t saved_stack_offset = (size_t)(t->stack_top - t->stack);
    size_t saved_temp_roots = vm->temp_root_count;

    JustValue callee = args[0];
    int call_argc = arg_count - 1;
    JustValue call_args[32];
    if (call_argc > 32) call_argc = 32;
    for (int i = 0; i < call_argc; i++) {
        call_args[i] = args[i + 1];
    }

    vm->error_value = JUST_NIL();
    vm->pcall_depth++;
    JustValue result = JUST_NIL();
    bool ok = just_vm_call_sync(vm, callee, (uint8_t)call_argc, call_args, &result);
    vm->pcall_depth--;

    if (ok) {
        just_vm_push(vm, JUST_BOOL(true));
        just_vm_push(vm, result);
        return 2;
    }

    // Unrecoverable sandbox errors (OOM, TIMEOUT, INTERRUPTED) cannot be caught by pcall!
    if (vm->fatal_error != JUST_INTERPRET_OK) {
        return -1;
    }

    just_vm_close_upvalues(t, t->stack + saved_stack_offset);
    t->frame_count = saved_frames;
    t->stack_top = t->stack + saved_stack_offset;
    vm->temp_root_count = saved_temp_roots;

    JustValue err_val = !JUST_IS_NIL(vm->error_value)
        ? vm->error_value
        : JUST_OBJ(just_string_from_cstr(&vm->heap, vm->error_message));
    vm->error_value = JUST_NIL();
    vm->error_message[0] = '\0';

    just_vm_push(vm, JUST_BOOL(false));
    just_vm_push(vm, err_val);
    return 2;
}

static int native_xpcall(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 2) {
        just_vm_runtime_error(vm, "xpcall expects at least 2 arguments (function, handler).");
        return -1;
    }
    JustObjThread* t = vm->current_thread;
    size_t saved_frames = t->frame_count;
    size_t saved_stack_offset = (size_t)(t->stack_top - t->stack);
    size_t saved_temp_roots = vm->temp_root_count;

    JustValue callee = args[0];
    JustValue handler = args[1];
    int call_argc = arg_count - 2;
    JustValue call_args[32];
    if (call_argc > 32) call_argc = 32;
    for (int i = 0; i < call_argc; i++) {
        call_args[i] = args[i + 2];
    }

    just_vm_gc_push_root(vm, handler);
    vm->error_value = JUST_NIL();
    vm->pcall_depth++;
    JustValue result = JUST_NIL();
    bool ok = just_vm_call_sync(vm, callee, (uint8_t)call_argc, call_args, &result);
    vm->pcall_depth--;

    if (ok) {
        just_vm_gc_pop_roots(vm, 1);
        just_vm_push(vm, JUST_BOOL(true));
        just_vm_push(vm, result);
        return 2;
    }

    // Unrecoverable sandbox errors (OOM, TIMEOUT, INTERRUPTED) cannot be caught by xpcall!
    if (vm->fatal_error != JUST_INTERPRET_OK) {
        return -1;
    }

    JustValue err_val = !JUST_IS_NIL(vm->error_value)
        ? vm->error_value
        : JUST_OBJ(just_string_from_cstr(&vm->heap, vm->error_message));
    vm->error_value = JUST_NIL();
    vm->error_message[0] = '\0';

    // Run handler BEFORE unwinding so `debug.traceback(err)` sees the failing call stack!
    JustValue handled = err_val;
    just_vm_gc_push_root(vm, err_val);
    vm->pcall_depth++;
    bool h_ok = just_vm_call_sync(vm, handler, 1, &err_val, &handled);
    vm->pcall_depth--;

    if (!h_ok && vm->fatal_error != JUST_INTERPRET_OK) {
        return -1;
    }

    // Now unwind the failed call's frames & stack back to the xpcall boundary.
    just_vm_close_upvalues(t, t->stack + saved_stack_offset);
    t->frame_count = saved_frames;
    t->stack_top = t->stack + saved_stack_offset;
    vm->temp_root_count = saved_temp_roots;

    if (!h_ok) {
        handled = JUST_OBJ(just_string_from_cstr(&vm->heap, "error in error handler"));
        vm->error_value = JUST_NIL();
        vm->error_message[0] = '\0';
    }

    just_vm_push(vm, JUST_BOOL(false));
    just_vm_push(vm, handled);
    return 2;
}

static int native_require(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_STRING(args[0])) {
        just_vm_runtime_error(vm, "require expects a module specifier string.");
        return -1;
    }
    JustValue exported = JUST_NIL();
    if (!just_require(vm, JUST_AS_CSTRING(args[0]), &exported)) {
        return -1;
    }
    just_vm_push(vm, exported);
    return 1;
}

void just_vm_register_builtins(JustVM* vm) {
    JustObjString* k_call = just_string_from_cstr(&vm->heap, "__call");
    vm->pairs_mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, vm->pairs_mt, JUST_OBJ(k_call),
                            JUST_OBJ(just_native_new(&vm->heap, native_pairs_next, k_call)));

    vm->ipairs_mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, vm->ipairs_mt, JUST_OBJ(k_call),
                            JUST_OBJ(just_native_new(&vm->heap, native_ipairs_next, k_call)));

    vm->enum_mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, vm->enum_mt,
                            JUST_OBJ(just_string_from_cstr(&vm->heap, "__type")),
                            JUST_OBJ(just_string_from_cstr(&vm->heap, "Enum")));
    just_table_make_readonly(vm->enum_mt);

    JustObjString* k_index = just_string_from_cstr(&vm->heap, "__index");
    JustObjString* k_meta  = just_string_from_cstr(&vm->heap, "__metatable");
    JustObjString* v_lock  = just_string_from_cstr(&vm->heap, "locked");

    JustObjTable* str_mod = just_build_std_string(vm);
    (void)just_table_rawset(&vm->heap, vm->modules,
                            JUST_OBJ(just_string_from_cstr(&vm->heap, "std/string")),
                            JUST_OBJ(str_mod));
    vm->string_mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, vm->string_mt, JUST_OBJ(k_index), JUST_OBJ(str_mod));
    (void)just_table_rawset(&vm->heap, vm->string_mt, JUST_OBJ(k_meta), JUST_OBJ(v_lock));
    just_table_make_readonly(vm->string_mt);

    JustObjTable* num_methods = just_build_number_methods(vm);
    vm->number_mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, vm->number_mt, JUST_OBJ(k_index), JUST_OBJ(num_methods));
    (void)just_table_rawset(&vm->heap, vm->number_mt, JUST_OBJ(k_meta), JUST_OBJ(v_lock));
    just_table_make_readonly(vm->number_mt);

    just_vm_define_native(vm, "assert", native_assert);
    just_vm_define_native(vm, "print", native_print);
    just_vm_define_native(vm, "tostring", native_tostring);
    just_vm_define_native(vm, "tonumber", native_tonumber);
    just_vm_define_native(vm, "type", native_type);
    just_vm_define_native(vm, "typeof", native_typeof);
    just_vm_define_native(vm, "setmetatable", native_setmetatable);
    just_vm_define_native(vm, "getmetatable", native_getmetatable);
    just_vm_define_native(vm, "rawget", native_rawget);
    just_vm_define_native(vm, "rawset", native_rawset);
    just_vm_define_native(vm, "rawequal", native_rawequal);
    just_vm_define_native(vm, "pairs", native_pairs);
    just_vm_define_native(vm, "ipairs", native_ipairs);
    just_vm_define_native(vm, "collectgarbage", native_collectgarbage);
    just_vm_define_native(vm, "error", native_error);
    just_vm_define_native(vm, "pcall", native_pcall);
    just_vm_define_native(vm, "xpcall", native_xpcall);
    just_vm_define_native(vm, "require", native_require);
}
