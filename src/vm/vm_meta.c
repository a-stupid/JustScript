#include "vm_internal.h"

#include <stdio.h>
#include <string.h>

bool just_vm_get_mm(JustVM* vm, JustValue value, JustMMTag tag, JustValue* out_mm) {
    JustObjTable* mt = nullptr;
    if (JUST_IS_TABLE(value)) {
        mt = JUST_AS_TABLE(value)->metatable;
    } else if (JUST_IS_USERDATA(value)) {
        mt = JUST_AS_USERDATA(value)->metatable;
    } else if (JUST_IS_STRING(value)) {
        mt = vm->string_mt;
    } else if (JUST_IS_NUMBER(value)) {
        mt = vm->number_mt;
    } else {
        return false;
    }
    if (mt == nullptr) {
        return false;
    }
    return just_table_map_get(&mt->entries, JUST_OBJ(vm->mm_keys[tag]), out_mm);
}

bool just_vm_get_binary_mm(
    JustVM* vm,
    JustValue a,
    JustValue b,
    JustMMTag tag,
    JustValue* out_mm
) {
    if (just_vm_get_mm(vm, a, tag, out_mm)) {
        return true;
    }
    return just_vm_get_mm(vm, b, tag, out_mm);
}

bool just_vm_get_metamethod(JustVM* vm, JustValue value, const char* name, JustValue* out_mm) {
    JustObjTable* mt = nullptr;
    if (JUST_IS_TABLE(value)) {
        mt = JUST_AS_TABLE(value)->metatable;
    } else if (JUST_IS_USERDATA(value)) {
        mt = JUST_AS_USERDATA(value)->metatable;
    } else if (JUST_IS_STRING(value)) {
        mt = vm->string_mt;
    } else if (JUST_IS_NUMBER(value)) {
        mt = vm->number_mt;
    } else {
        return false;
    }
    if (mt == nullptr) {
        return false;
    }
    JustObjString* key = just_string_from_cstr(&vm->heap, name);
    return just_table_map_get(&mt->entries, JUST_OBJ(key), out_mm);
}

bool just_vm_get_binary_metamethod(
    JustVM* vm,
    JustValue a,
    JustValue b,
    const char* name,
    JustValue* out_mm
) {
    if (just_vm_get_metamethod(vm, a, name, out_mm)) {
        return true;
    }
    return just_vm_get_metamethod(vm, b, name, out_mm);
}

JustObjString* just_vm_typeof(JustVM* vm, JustValue value) {
    JustValue mm = JUST_NIL();
    if (just_vm_get_mm(vm, value, JUST_MM_TYPE, &mm)) {
        if (JUST_IS_STRING(mm)) {
            return JUST_AS_STRING(mm);
        }
        JustValue res = JUST_NIL();
        if (just_vm_call_sync(vm, mm, 1, &value, &res) && JUST_IS_STRING(res)) {
            return JUST_AS_STRING(res);
        }
    }
    return just_string_from_cstr(&vm->heap, just_value_type_name(value));
}

JustObjString* just_vm_tostring(JustVM* vm, JustValue value) {
    JustValue mm = JUST_NIL();
    if (just_vm_get_mm(vm, value, JUST_MM_TOSTRING, &mm)) {
        JustValue res = JUST_NIL();
        if (just_vm_call_sync(vm, mm, 1, &value, &res)) {
            if (JUST_IS_STRING(res)) {
                return JUST_AS_STRING(res);
            }
            return just_vm_tostring(vm, res);
        }
        return nullptr;
    }

    if (JUST_IS_STRING(value)) {
        return JUST_AS_STRING(value);
    }
    if (JUST_IS_NIL(value)) {
        return just_string_from_cstr(&vm->heap, "nil");
    }
    if (JUST_IS_BOOL(value)) {
        return just_string_from_cstr(&vm->heap, JUST_AS_BOOL(value) ? "true" : "false");
    }

    char buf[96];
    if (JUST_IS_NUMBER(value)) {
        int n = snprintf(buf, sizeof(buf), "%.14g", JUST_AS_NUMBER(value));
        return just_string_copy(&vm->heap, buf, n > 0 ? (size_t)n : 0);
    }

    JustObjString* tname = just_vm_typeof(vm, value);
    int n = snprintf(buf, sizeof(buf), "<%s %p>", tname->chars, (void*)JUST_AS_OBJ(value));
    return just_string_copy(&vm->heap, buf, n > 0 ? (size_t)n : 0);
}

bool just_vm_table_get(JustVM* vm, JustValue target, JustValue key, JustValue* out_val) {
    JustValue cur = target;
    for (int depth = 0; depth <= JUST_MAX_METATABLE_DEPTH; depth++) {
        if (JUST_IS_TABLE(cur)) {
            JustObjTable* tbl = JUST_AS_TABLE(cur);
            if (just_table_rawget(tbl, key, out_val)) {
                return true;
            }
        } else if (!JUST_IS_STRING(cur) && !JUST_IS_NUMBER(cur) && !JUST_IS_USERDATA(cur)) {
            JustObjString* tname = just_vm_typeof(vm, cur);
            just_vm_runtime_error(vm, "Attempt to index a %s value.", tname->chars);
            return false;
        }

        JustValue mm = JUST_NIL();
        if (!just_vm_get_mm(vm, cur, JUST_MM_INDEX, &mm)) {
            if (!JUST_IS_TABLE(cur)) {
                JustObjString* tname = just_vm_typeof(vm, cur);
                just_vm_runtime_error(vm, "Attempt to index a %s value.", tname->chars);
                return false;
            }
            *out_val = JUST_NIL();
            return true;
        }

        if (JUST_IS_TABLE(mm)) {
            cur = mm;
            continue;
        }

        JustValue args[2] = { cur, key };
        return just_vm_call_sync(vm, mm, 2, args, out_val);
    }

    just_vm_runtime_error(vm, "__index metatable chain too deep (max %d).", JUST_MAX_METATABLE_DEPTH);
    return false;
}

bool just_vm_table_set(JustVM* vm, JustValue target, JustValue key, JustValue value) {
    JustValue cur = target;
    for (int depth = 0; depth <= JUST_MAX_METATABLE_DEPTH; depth++) {
        if (JUST_IS_USERDATA(cur)) {
            JustValue mm = JUST_NIL();
            if (!just_vm_get_mm(vm, cur, JUST_MM_NEWINDEX, &mm)) {
                JustObjString* tname = just_vm_typeof(vm, cur);
                just_vm_runtime_error(vm, "Attempt to assign property on %s value.", tname->chars);
                return false;
            }
            if (JUST_IS_TABLE(mm)) {
                cur = mm;
                continue;
            }
            JustValue args[3] = { cur, key, value };
            return just_vm_call_sync(vm, mm, 3, args, nullptr);
        }

        if (!JUST_IS_TABLE(cur)) {
            JustObjString* tname = just_vm_typeof(vm, cur);
            just_vm_runtime_error(vm, "Attempt to index a %s value.", tname->chars);
            return false;
        }

        JustObjTable* tbl = JUST_AS_TABLE(cur);
        if (tbl->is_readonly) {
            just_vm_runtime_error(vm, "Attempt to modify a readonly table.");
            return false;
        }

        JustValue existing = JUST_NIL();
        if (just_table_rawget(tbl, key, &existing)) {
            (void)just_table_rawset(&vm->heap, tbl, key, value);
            return true;
        }

        JustValue mm = JUST_NIL();
        if (!just_vm_get_mm(vm, cur, JUST_MM_NEWINDEX, &mm)) {
            if (!JUST_IS_NIL(value) && !just_vm_check_table_cap(vm, tbl)) {
                return false;
            }
            (void)just_table_rawset(&vm->heap, tbl, key, value);
            return true;
        }

        if (JUST_IS_TABLE(mm)) {
            cur = mm;
            continue;
        }

        JustValue args[3] = { cur, key, value };
        return just_vm_call_sync(vm, mm, 3, args, nullptr);
    }

    just_vm_runtime_error(vm, "__newindex metatable chain too deep (max %d).", JUST_MAX_METATABLE_DEPTH);
    return false;
}

bool just_vm_concat_values(JustVM* vm) {
    JustObjThread* t = vm->current_thread;
    JustValue b = just_vm_stack_pop(t);
    JustValue a = just_vm_stack_pop(t);
    just_vm_gc_push_root(vm, a);
    just_vm_gc_push_root(vm, b);

    JustValue mm = JUST_NIL();
    if (just_vm_get_binary_mm(vm, a, b, JUST_MM_CONCAT, &mm)) {
        JustValue args[2] = { a, b };
        JustValue res = JUST_NIL();
        bool ok = just_vm_call_sync(vm, mm, 2, args, &res);
        just_vm_gc_pop_roots(vm, 2);
        if (!ok) {
            return false;
        }
        just_vm_push(vm, res);
        return true;
    }

    JustObjString* sa = just_vm_tostring(vm, a);
    if (sa == nullptr) {
        just_vm_gc_pop_roots(vm, 2);
        return false;
    }
    just_vm_gc_push_root(vm, JUST_OBJ(sa));

    JustObjString* sb = just_vm_tostring(vm, b);
    if (sb == nullptr) {
        just_vm_gc_pop_roots(vm, 3);
        return false;
    }
    just_vm_gc_push_root(vm, JUST_OBJ(sb));

    size_t total = sa->length + sb->length;
    if (!just_vm_check_string_cap(vm, total)) {
        just_vm_gc_pop_roots(vm, 4);
        return false;
    }

    char* combined = JUST_ALLOCATE(&vm->heap, char, total + 1);
    if (sa->length > 0) memcpy(combined, sa->chars, sa->length);
    if (sb->length > 0) memcpy(combined + sa->length, sb->chars, sb->length);
    combined[total] = '\0';

    JustObjString* result = just_string_copy(&vm->heap, combined, total);
    JUST_FREE_ARRAY(&vm->heap, char, combined, total + 1);
    just_vm_gc_pop_roots(vm, 4);
    just_vm_push(vm, JUST_OBJ(result));
    return true;
}

bool just_vm_try_binary_mm(
    JustVM* vm,
    JustValue a,
    JustValue b,
    JustMMTag tag,
    const char* op_label
) {
    just_vm_gc_push_root(vm, a);
    just_vm_gc_push_root(vm, b);

    JustValue mm = JUST_NIL();
    if (just_vm_get_binary_mm(vm, a, b, tag, &mm)) {
        JustValue args[2] = { a, b };
        JustValue res = JUST_NIL();
        bool ok = just_vm_call_sync(vm, mm, 2, args, &res);
        just_vm_gc_pop_roots(vm, 2);
        if (!ok) {
            return false;
        }
        just_vm_push(vm, res);
        return true;
    }
    JustObjString* ta = just_vm_typeof(vm, a);
    just_vm_gc_push_root(vm, JUST_OBJ(ta));
    JustObjString* tb = just_vm_typeof(vm, b);
    just_vm_runtime_error(vm, "Cannot %s %s and %s.", op_label, ta->chars, tb->chars);
    just_vm_gc_pop_roots(vm, 3);
    return false;
}
