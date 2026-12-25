#include "vm_internal.h"

#include <math.h>
#include <string.h>

static bool combine_function_value(
    JustVM* vm,
    JustValue cur_val,
    JustObjClosure* new_cls,
    JustValue* out_val
) {
    if (JUST_IS_CLOSURE(cur_val)) {
        JustObjClosure* old_cls = JUST_AS_CLOSURE(cur_val);
        JustObjFunction* old_fn = old_cls->function;
        JustObjFunction* new_fn = new_cls->function;
        if (old_fn->is_variadic == new_fn->is_variadic && old_fn->arity == new_fn->arity) {
            *out_val = JUST_OBJ(new_cls);
            return true;
        }
        if (old_fn->has_defaults || new_fn->has_defaults) {
            just_vm_runtime_error(
                vm,
                "Cannot overload function '%s' when a definition uses default parameters.",
                new_fn->name != nullptr ? new_fn->name->chars : "fn"
            );
            return false;
        }
        JustObjOverload* ov = just_overload_new(&vm->heap, new_fn->name);
        (void)just_overload_register(&vm->heap, ov, old_cls);
        (void)just_overload_register(&vm->heap, ov, new_cls);
        *out_val = JUST_OBJ(ov);
        return true;
    }

    if (JUST_IS_OVERLOAD(cur_val)) {
        JustObjOverload* ov = JUST_AS_OVERLOAD(cur_val);
        if (new_cls->function->has_defaults) {
            just_vm_runtime_error(
                vm,
                "Cannot overload function '%s' with default parameters.",
                new_cls->function->name != nullptr ? new_cls->function->name->chars : "fn"
            );
            return false;
        }
        (void)just_overload_register(&vm->heap, ov, new_cls);
        *out_val = cur_val;
        return true;
    }

    *out_val = JUST_OBJ(new_cls);
    return true;
}

JustInterpretResult just_vm_run_until(JustVM* vm, size_t stop_frame_count, JustValue* out_result) {
    JustObjThread* t = vm->current_thread;
    JustCallFrame* frame = &t->frames[t->frame_count - 1];

#define READ_BYTE() (*frame->ip++)
#define READ_SHORT() \
    (frame->ip += 2, (uint16_t)(((uint16_t)frame->ip[-2] << 8) | frame->ip[-1]))
#define READ_CONSTANT() (frame->closure->function->chunk.constants.values[READ_BYTE()])
#define READ_STRING()   JUST_AS_STRING(READ_CONSTANT())

#define BINARY_NUM_OP(op, mm_name, label)                                        \
    do {                                                                         \
        JustValue b = just_vm_stack_pop(t);                                              \
        JustValue a = just_vm_stack_pop(t);                                              \
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {                            \
            just_vm_push(vm, JUST_NUMBER(JUST_AS_NUMBER(a) op JUST_AS_NUMBER(b))); \
        } else {                                                                 \
            if (!just_vm_try_binary_mm(vm, a, b, mm_name, label)) {                      \
                return JUST_INTERPRET_RUNTIME_ERROR;                             \
            }                                                                    \
            frame = &t->frames[t->frame_count - 1];                              \
        }                                                                        \
    } while (false)

#define BINARY_BIT_OP(op, mm_name, label)                                        \
    do {                                                                         \
        JustValue b = just_vm_stack_pop(t);                                              \
        JustValue a = just_vm_stack_pop(t);                                              \
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {                            \
            int64_t ia = (int64_t)JUST_AS_NUMBER(a);                             \
            int64_t ib = (int64_t)JUST_AS_NUMBER(b);                             \
            just_vm_push(vm, JUST_NUMBER((double)(ia op ib)));                   \
        } else {                                                                 \
            if (!just_vm_try_binary_mm(vm, a, b, mm_name, label)) {                      \
                return JUST_INTERPRET_RUNTIME_ERROR;                             \
            }                                                                    \
            frame = &t->frames[t->frame_count - 1];                              \
        }                                                                        \
    } while (false)

    for (;;) {
        JustOpCode instruction = (JustOpCode)READ_BYTE();
        switch (instruction) {
            case OP_CONSTANT:
                just_vm_push(vm, READ_CONSTANT());
                break;
            case OP_CONSTANT_LONG: {
                uint16_t idx = READ_SHORT();
                just_vm_push(vm, frame->closure->function->chunk.constants.values[idx]);
                break;
            }
            case OP_NIL:   just_vm_push(vm, JUST_NIL()); break;
            case OP_TRUE:  just_vm_push(vm, JUST_BOOL(true)); break;
            case OP_FALSE: just_vm_push(vm, JUST_BOOL(false)); break;
            case OP_POP:   (void)just_vm_stack_pop(t); break;
            case OP_DUP:   just_vm_push(vm, just_vm_stack_peek(t, 0)); break;
            case OP_DUP2: {
                JustValue b = just_vm_stack_peek(t, 0);
                JustValue a = just_vm_stack_peek(t, 1);
                just_vm_push(vm, a);
                just_vm_push(vm, b);
                break;
            }

            case OP_GET_LOCAL: {
                uint8_t slot = READ_BYTE();
                just_vm_push(vm, frame->slots[slot]);
                break;
            }
            case OP_SET_LOCAL: {
                uint8_t slot = READ_BYTE();
                frame->slots[slot] = just_vm_stack_peek(t, 0);
                break;
            }
            case OP_GET_UPVALUE: {
                uint8_t slot = READ_BYTE();
                just_vm_push(vm, *frame->closure->upvalues[slot]->location);
                break;
            }
            case OP_SET_UPVALUE: {
                uint8_t slot = READ_BYTE();
                *frame->closure->upvalues[slot]->location = just_vm_stack_peek(t, 0);
                break;
            }
            case OP_GET_MODULE: {
                JustObjString* name = READ_STRING();
                JustObjTable* env = frame->closure->module_env != nullptr
                    ? frame->closure->module_env
                    : vm->module_env;
                JustValue val = JUST_NIL();
                if (!just_table_rawget(env, JUST_OBJ(name), &val) &&
                    !just_table_rawget(vm->builtins, JUST_OBJ(name), &val)) {
                    just_vm_runtime_error(vm, "Undefined variable '%s'.", name->chars);
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                just_vm_push(vm, val);
                break;
            }
            case OP_GET_MODULE_OPT: {
                JustObjString* name = READ_STRING();
                JustObjTable* env = frame->closure->module_env != nullptr
                    ? frame->closure->module_env
                    : vm->module_env;
                JustValue val = JUST_NIL();
                (void)just_table_rawget(env, JUST_OBJ(name), &val);
                just_vm_push(vm, val);
                break;
            }
            case OP_SET_MODULE: {
                JustObjString* name = READ_STRING();
                JustObjTable* env = frame->closure->module_env != nullptr
                    ? frame->closure->module_env
                    : vm->module_env;
                (void)just_table_map_set_keep_nil(&vm->heap, &env->entries, JUST_OBJ(name), just_vm_stack_peek(t, 0));
                break;
            }
            case OP_EXPORT_PUBLIC: {
                JustObjString* name = READ_STRING();
                JustObjTable* exports = frame->closure->module_exports != nullptr
                    ? frame->closure->module_exports
                    : vm->module_exports;
                (void)just_table_map_set_keep_nil(&vm->heap, &exports->entries, JUST_OBJ(name), just_vm_stack_peek(t, 0));
                break;
            }
            case OP_MAKE_READONLY: {
                JustValue top = just_vm_stack_peek(t, 0);
                if (JUST_IS_TABLE(top)) {
                    just_table_make_readonly(JUST_AS_TABLE(top));
                }
                break;
            }
            case OP_MAKE_ENUM: {
                JustValue top = just_vm_stack_peek(t, 0);
                if (JUST_IS_TABLE(top)) {
                    JustObjTable* tbl = JUST_AS_TABLE(top);
                    just_table_set_metatable(tbl, vm->enum_mt);
                    just_table_make_readonly(tbl);
                }
                break;
            }

            case OP_NEW_TABLE: {
                JustObjTable* tbl = just_table_new(&vm->heap);
                just_vm_push(vm, JUST_OBJ(tbl));
                break;
            }
            case OP_INIT_FIELD: {
                JustValue val = just_vm_stack_peek(t, 0);
                JustValue key = just_vm_stack_peek(t, 1);
                JustObjTable* tbl = JUST_AS_TABLE(just_vm_stack_peek(t, 2));
                (void)just_table_rawset(&vm->heap, tbl, key, val);
                (void)just_vm_stack_pop(t);
                (void)just_vm_stack_pop(t);
                break;
            }
            case OP_APPEND_ARRAY: {
                JustValue val = just_vm_stack_peek(t, 0);
                JustObjTable* tbl = JUST_AS_TABLE(just_vm_stack_peek(t, 1));
                double idx = 0.0;
                JustValue dummy = JUST_NIL();
                while (just_table_rawget(tbl, JUST_NUMBER(idx), &dummy)) {
                    idx += 1.0;
                }
                (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER(idx), val);
                (void)just_vm_stack_pop(t);
                break;
            }
            case OP_SPREAD_ARRAY: {
                JustValue src_val = just_vm_stack_peek(t, 0);
                JustObjTable* dst = JUST_AS_TABLE(just_vm_stack_peek(t, 1));
                if (!JUST_IS_TABLE(src_val)) {
                    JustObjString* ts = just_vm_typeof(vm, src_val);
                    just_vm_runtime_error(vm, "Spread '...' expects a table, got %s.", ts->chars);
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                JustObjTable* src = JUST_AS_TABLE(src_val);
                double dst_idx = 0.0;
                JustValue dummy = JUST_NIL();
                while (just_table_rawget(dst, JUST_NUMBER(dst_idx), &dummy)) {
                    dst_idx += 1.0;
                }
                double src_idx = 0.0;
                JustValue elem = JUST_NIL();
                while (just_table_rawget(src, JUST_NUMBER(src_idx), &elem)) {
                    (void)just_table_rawset(&vm->heap, dst, JUST_NUMBER(dst_idx), elem);
                    dst_idx += 1.0;
                    src_idx += 1.0;
                }
                (void)just_vm_stack_pop(t);
                break;
            }
            case OP_SPREAD_TABLE: {
                JustValue src_val = just_vm_stack_peek(t, 0);
                JustObjTable* dst = JUST_AS_TABLE(just_vm_stack_peek(t, 1));
                if (!JUST_IS_TABLE(src_val)) {
                    JustObjString* ts = just_vm_typeof(vm, src_val);
                    just_vm_runtime_error(vm, "Spread '...' expects a table, got %s.", ts->chars);
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                JustObjTable* src = JUST_AS_TABLE(src_val);
                for (size_t i = 0; i < src->entries.capacity; i++) {
                    JustTableEntry* e = &src->entries.entries[i];
                    if (!JUST_IS_NIL(e->key)) {
                        (void)just_table_rawset(&vm->heap, dst, e->key, e->value);
                    }
                }
                (void)just_vm_stack_pop(t);
                break;
            }
            case OP_GET_TABLE: {
                JustValue key = just_vm_stack_pop(t);
                JustValue obj = just_vm_stack_pop(t);
                just_vm_gc_push_root(vm, obj);
                just_vm_gc_push_root(vm, key);
                JustValue val = JUST_NIL();
                bool ok = just_vm_table_get(vm, obj, key, &val);
                just_vm_gc_pop_roots(vm, 2);
                if (!ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                just_vm_push(vm, val);
                break;
            }
            case OP_SET_TABLE: {
                JustValue val = just_vm_stack_pop(t);
                JustValue key = just_vm_stack_pop(t);
                JustValue obj = just_vm_stack_pop(t);
                just_vm_gc_push_root(vm, obj);
                just_vm_gc_push_root(vm, key);
                just_vm_gc_push_root(vm, val);
                bool ok = just_vm_table_set(vm, obj, key, val);
                just_vm_gc_pop_roots(vm, 3);
                if (!ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                just_vm_push(vm, val);
                break;
            }

            case OP_ADD: BINARY_NUM_OP(+, "__add", "add"); break;
            case OP_SUB: BINARY_NUM_OP(-, "__sub", "subtract"); break;
            case OP_MUL: BINARY_NUM_OP(*, "__mul", "multiply"); break;
            case OP_DIV: BINARY_NUM_OP(/, "__div", "divide"); break;
            case OP_MOD: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_NUMBER(fmod(JUST_AS_NUMBER(a), JUST_AS_NUMBER(b))));
                } else {
                    if (!just_vm_try_binary_mm(vm, a, b, "__mod", "modulo")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_NEGATE: {
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a)) {
                    just_vm_push(vm, JUST_NUMBER(-JUST_AS_NUMBER(a)));
                } else {
                    JustValue mm = JUST_NIL();
                    if (just_vm_get_metamethod(vm, a, "__unm", &mm)) {
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 1, &a, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        just_vm_push(vm, res);
                    } else {
                        JustObjString* ta = just_vm_typeof(vm, a);
                        just_vm_runtime_error(vm, "Cannot negate %s.", ta->chars);
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                }
                break;
            }
            case OP_NOT: {
                JustValue v = just_vm_stack_pop(t);
                just_vm_push(vm, JUST_BOOL(just_value_is_falsy(v)));
                break;
            }
            case OP_LEN: {
                JustValue v = just_vm_stack_pop(t);
                if (JUST_IS_STRING(v)) {
                    just_vm_push(vm, JUST_NUMBER((double)JUST_AS_STRING(v)->length));
                } else if (JUST_IS_TABLE(v)) {
                    JustValue mm = JUST_NIL();
                    if (just_vm_get_metamethod(vm, v, "__len", &mm)) {
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 1, &v, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        just_vm_push(vm, res);
                    } else {
                        // Count contiguous 0-based array elements: 0, 1, 2, ...
                        JustObjTable* tbl = JUST_AS_TABLE(v);
                        double n = 0.0;
                        JustValue dummy = JUST_NIL();
                        while (just_table_rawget(tbl, JUST_NUMBER(n), &dummy)) {
                            n += 1.0;
                        }
                        just_vm_push(vm, JUST_NUMBER(n));
                    }
                } else {
                    JustObjString* tv = just_vm_typeof(vm, v);
                    just_vm_runtime_error(vm, "Attempt to get length of %s.", tv->chars);
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                break;
            }
            case OP_CONCAT: {
                if (!just_vm_concat_values(vm)) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                break;
            }

            case OP_BAND: BINARY_BIT_OP(&, "__band", "bitwise-and"); break;
            case OP_BOR:  BINARY_BIT_OP(|, "__bor", "bitwise-or"); break;
            case OP_BXOR: BINARY_BIT_OP(^, "__bxor", "bitwise-xor"); break;
            case OP_BNOT: {
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a)) {
                    int64_t ia = (int64_t)JUST_AS_NUMBER(a);
                    just_vm_push(vm, JUST_NUMBER((double)(~ia)));
                } else {
                    JustValue mm = JUST_NIL();
                    if (just_vm_get_metamethod(vm, a, "__bnot", &mm)) {
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 1, &a, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        just_vm_push(vm, res);
                    } else {
                        JustObjString* ta = just_vm_typeof(vm, a);
                        just_vm_runtime_error(vm, "Cannot bitwise-not %s.", ta->chars);
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                }
                break;
            }
            case OP_SHL: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    int64_t shift = (int64_t)JUST_AS_NUMBER(b);
                    uint64_t ua = (uint64_t)(int64_t)JUST_AS_NUMBER(a);
                    uint64_t res = (shift < 0 || shift >= 64) ? 0u : (ua << (unsigned)shift);
                    just_vm_push(vm, JUST_NUMBER((double)(int64_t)res));
                } else {
                    if (!just_vm_try_binary_mm(vm, a, b, "__shl", "shift-left")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_SHR: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    int64_t shift = (int64_t)JUST_AS_NUMBER(b);
                    int64_t ia = (int64_t)JUST_AS_NUMBER(a);
                    int64_t res = (shift < 0 || shift >= 64) ? (ia < 0 ? -1 : 0) : (ia >> (unsigned)shift);
                    just_vm_push(vm, JUST_NUMBER((double)res));
                } else {
                    if (!just_vm_try_binary_mm(vm, a, b, "__shr", "shift-right")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }

            case OP_EQUAL:
            case OP_NOT_EQUAL: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                bool eq = just_values_equal(a, b);
                if (!eq && JUST_IS_TABLE(a) && JUST_IS_TABLE(b)) {
                    JustValue mm = JUST_NIL();
                    if (just_vm_get_binary_metamethod(vm, a, b, "__eq", &mm)) {
                        JustValue args[2] = { a, b };
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 2, args, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        eq = !just_value_is_falsy(res);
                    }
                }
                just_vm_push(vm, JUST_BOOL(instruction == OP_EQUAL ? eq : !eq));
                break;
            }
            case OP_LESS: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) < JUST_AS_NUMBER(b)));
                } else {
                    if (!just_vm_try_binary_mm(vm, a, b, "__lt", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_LESS_EQUAL: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) <= JUST_AS_NUMBER(b)));
                } else {
                    if (!just_vm_try_binary_mm(vm, a, b, "__le", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_GREATER: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) > JUST_AS_NUMBER(b)));
                } else {
                    // a > b  <=>  b < a (__lt)
                    if (!just_vm_try_binary_mm(vm, b, a, "__lt", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_GREATER_EQUAL: {
                JustValue b = just_vm_stack_pop(t);
                JustValue a = just_vm_stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) >= JUST_AS_NUMBER(b)));
                } else {
                    // a >= b  <=>  b <= a (__le)
                    if (!just_vm_try_binary_mm(vm, b, a, "__le", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }

            case OP_JUMP: {
                uint16_t offset = READ_SHORT();
                frame->ip += offset;
                break;
            }
            case OP_JUMP_IF_FALSE: {
                uint16_t offset = READ_SHORT();
                if (just_value_is_falsy(just_vm_stack_peek(t, 0))) {
                    frame->ip += offset;
                }
                break;
            }
            case OP_JUMP_IF_TRUE: {
                uint16_t offset = READ_SHORT();
                if (!just_value_is_falsy(just_vm_stack_peek(t, 0))) {
                    frame->ip += offset;
                }
                break;
            }
            case OP_LOOP: {
                uint16_t offset = READ_SHORT();
                frame->ip -= offset;
                break;
            }

            case OP_CLOSURE: {
                JustObjFunction* fn = JUST_AS_FUNCTION(READ_CONSTANT());
                JustObjClosure* closure = just_closure_new(&vm->heap, fn);
                closure->module_env = frame->closure->module_env;
                closure->module_exports = frame->closure->module_exports;
                closure->module_dir = frame->closure->module_dir;
                just_vm_push(vm, JUST_OBJ(closure));
                for (uint16_t i = 0; i < closure->upvalue_count; i++) {
                    uint8_t is_local = READ_BYTE();
                    uint8_t index = READ_BYTE();
                    if (is_local) {
                        closure->upvalues[i] = just_vm_capture_upvalue(vm, frame->slots + index);
                    } else {
                        closure->upvalues[i] = frame->closure->upvalues[index];
                    }
                }
                break;
            }
            case OP_CLOSE_UPVALUE: {
                just_vm_close_upvalues(t, t->stack_top - 1);
                (void)just_vm_stack_pop(t);
                break;
            }
            case OP_REGISTER_OVERLOAD: {
                JustValue cls_val = just_vm_stack_peek(t, 0);
                JustValue cur_val = just_vm_stack_peek(t, 1);
                if (!JUST_IS_CLOSURE(cls_val)) {
                    just_vm_runtime_error(vm, "Internal error: function target is not a closure.");
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                vm->heap.gc_suppress_depth++;
                JustValue combined = JUST_NIL();
                bool ok = combine_function_value(vm, cur_val, JUST_AS_CLOSURE(cls_val), &combined);
                vm->heap.gc_suppress_depth--;
                if (!ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                (void)just_vm_stack_pop(t);
                t->stack_top[-1] = combined;
                break;
            }
            case OP_DEFINE_METHOD: {
                JustValue cls_val = just_vm_stack_pop(t);
                JustValue key_val = just_vm_stack_pop(t);
                JustValue obj_val = just_vm_stack_pop(t);
                just_vm_gc_push_root(vm, obj_val);
                just_vm_gc_push_root(vm, key_val);
                just_vm_gc_push_root(vm, cls_val);
                JustValue final_val = cls_val;
                if (JUST_IS_TABLE(obj_val) && JUST_IS_CLOSURE(cls_val)) {
                    JustValue cur_val = JUST_NIL();
                    (void)just_table_rawget(JUST_AS_TABLE(obj_val), key_val, &cur_val);
                    vm->heap.gc_suppress_depth++;
                    bool comb_ok = combine_function_value(vm, cur_val, JUST_AS_CLOSURE(cls_val), &final_val);
                    vm->heap.gc_suppress_depth--;
                    if (!comb_ok) {
                        just_vm_gc_pop_roots(vm, 3);
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                }
                just_vm_gc_push_root(vm, final_val);
                bool set_ok = just_vm_table_set(vm, obj_val, key_val, final_val);
                just_vm_gc_pop_roots(vm, 4);
                if (!set_ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                break;
            }
            case OP_GET_METHOD: {
                JustObjString* name = READ_STRING();
                JustValue obj = just_vm_stack_peek(t, 0);
                JustValue method = JUST_NIL();
                bool ok = just_vm_table_get(vm, obj, JUST_OBJ(name), &method);
                if (!ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                just_vm_gc_push_root(vm, method);
                just_vm_stack_ensure(vm, 1);
                just_vm_gc_pop_roots(vm, 1);
                JustValue receiver = t->stack_top[-1];
                t->stack_top[-1] = method;
                *t->stack_top++ = receiver;
                frame = &t->frames[t->frame_count - 1];
                break;
            }
            case OP_PREP_ITER: {
                JustValue iter_val = just_vm_stack_peek(t, 0);
                JustValue mm = JUST_NIL();
                if (JUST_IS_TABLE(iter_val) && !just_vm_get_metamethod(vm, iter_val, "__call", &mm)) {
                    vm->heap.gc_suppress_depth++;
                    JustObjTable* state = just_table_new(&vm->heap);
                    (void)just_table_rawset(&vm->heap, state,
                                            JUST_OBJ(just_string_from_cstr(&vm->heap, "_t")), iter_val);
                    (void)just_table_rawset(&vm->heap, state,
                                            JUST_OBJ(just_string_from_cstr(&vm->heap, "_i")), JUST_NUMBER(0));
                    just_table_set_metatable(state, vm->pairs_mt);
                    t->stack_top[-1] = JUST_OBJ(state);
                    vm->heap.gc_suppress_depth--;
                }
                break;
            }
            case OP_CALL: {
                uint8_t arg_count = READ_BYTE();
                uint8_t expected = READ_BYTE();
                if (!just_vm_call_value_depth(vm, just_vm_stack_peek(t, arg_count), arg_count, expected, 0)) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                if (vm->yield_requested) {
                    return JUST_INTERPRET_OK;
                }
                frame = &t->frames[t->frame_count - 1];
                break;
            }
            case OP_CALL_NAMED: {
                uint8_t pos_count = READ_BYTE();
                uint8_t named_count = READ_BYTE();
                uint8_t expected = READ_BYTE();
                size_t total_slots = (size_t)pos_count + 2u * (size_t)named_count;
                if (!just_vm_call_value_named_depth(
                        vm, just_vm_stack_peek(t, total_slots), pos_count, named_count, expected, 0)) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                if (vm->yield_requested) {
                    return JUST_INTERPRET_OK;
                }
                frame = &t->frames[t->frame_count - 1];
                break;
            }
            case OP_CALL_SPREAD: {
                uint8_t prefix_count = READ_BYTE();
                uint8_t named_count = READ_BYTE();
                uint8_t expected = READ_BYTE();
                size_t named_slots = 2u * (size_t)named_count;

                vm->heap.gc_suppress_depth++;
                JustValue named_buf[512];
                if (named_slots > 0) {
                    JustValue* named_base = t->stack_top - named_slots;
                    memcpy(named_buf, named_base, sizeof(JustValue) * named_slots);
                    t->stack_top -= named_slots;
                }
                JustValue tbl_val = just_vm_stack_pop(t);
                if (!JUST_IS_TABLE(tbl_val)) {
                    vm->heap.gc_suppress_depth--;
                    just_vm_runtime_error(vm, "Internal error: spread argument list is not a table.");
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                JustObjTable* args_tbl = JUST_AS_TABLE(tbl_val);
                size_t spread_n = 0;
                JustValue dummy = JUST_NIL();
                while (just_table_rawget(args_tbl, JUST_NUMBER((double)spread_n), &dummy)) {
                    spread_n++;
                    if ((size_t)prefix_count + spread_n > 255u) {
                        vm->heap.gc_suppress_depth--;
                        just_vm_runtime_error(vm, "Too many arguments in spread call (max 255).");
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                }
                just_vm_stack_ensure(vm, spread_n + named_slots);
                for (size_t i = 0; i < spread_n; i++) {
                    JustValue elem = JUST_NIL();
                    (void)just_table_rawget(args_tbl, JUST_NUMBER((double)i), &elem);
                    *t->stack_top++ = elem;
                }
                if (named_slots > 0) {
                    memcpy(t->stack_top, named_buf, sizeof(JustValue) * named_slots);
                    t->stack_top += named_slots;
                }
                vm->heap.gc_suppress_depth--;

                uint8_t total_pos = (uint8_t)((size_t)prefix_count + spread_n);
                bool ok = false;
                if (named_count == 0) {
                    ok = just_vm_call_value_depth(
                        vm, just_vm_stack_peek(t, total_pos), total_pos, expected, 0
                    );
                } else {
                    size_t total_slots = (size_t)total_pos + named_slots;
                    ok = just_vm_call_value_named_depth(
                        vm, just_vm_stack_peek(t, total_slots), total_pos, named_count, expected, 0
                    );
                }
                if (!ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                if (vm->yield_requested) {
                    return JUST_INTERPRET_OK;
                }
                frame = &t->frames[t->frame_count - 1];
                break;
            }
            case OP_RETURN: {
                uint8_t ret_count = READ_BYTE();
                JustValue* ret_base = t->stack_top - ret_count;

                just_vm_close_upvalues(t, frame->slots);

                uint8_t expected = frame->expected_results;
                JustValue* frame_slots = frame->slots;
                t->frame_count--;

                if (t->frame_count == 0) {
                    JustValue final_val = (ret_count > 0) ? ret_base[0] : JUST_NIL();
                    uint8_t copy_ret = ret_count > JUST_YIELD_VALUES_MAX
                        ? (uint8_t)JUST_YIELD_VALUES_MAX
                        : ret_count;
                    t->yield_count = copy_ret;
                    for (uint8_t i = 0; i < copy_ret; i++) {
                        t->yield_values[i] = ret_base[i];
                    }
                    t->stack_top = t->stack;
                    if (out_result != nullptr) {
                        *out_result = final_val;
                    }
                    return JUST_INTERPRET_OK;
                }

                JustValue temp[32];
                uint8_t copy_n = ret_count < expected ? ret_count : expected;
                if (copy_n > 32) copy_n = 32;
                for (uint8_t i = 0; i < copy_n; i++) {
                    temp[i] = ret_base[i];
                }

                t->stack_top = frame_slots;
                for (uint8_t i = 0; i < expected; i++) {
                    just_vm_push(vm, i < copy_n ? temp[i] : JUST_NIL());
                }

                if (t->frame_count == stop_frame_count) {
                    return JUST_INTERPRET_OK;
                }

                frame = &t->frames[t->frame_count - 1];
                break;
            }
        }
    }

#undef READ_BYTE
#undef READ_SHORT
#undef READ_CONSTANT
#undef READ_STRING
#undef BINARY_NUM_OP
#undef BINARY_BIT_OP
}

