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

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-label-as-value"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

JustInterpretResult just_vm_run_until(JustVM* vm, size_t stop_frame_count, JustValue* out_result) {
    JustObjThread* t = vm->current_thread;
    JustCallFrame* frame = &t->frames[t->frame_count - 1];
    const uint8_t* ip = frame->ip;
    JustValue* slots = frame->slots;
    const JustValue* constants = frame->closure->function->chunk.constants.values;

#define SYNC_FRAME()  (frame->ip = ip)
#define LOAD_FRAME()  do { \
    frame = &t->frames[t->frame_count - 1]; \
    ip = frame->ip; \
    slots = frame->slots; \
    constants = frame->closure->function->chunk.constants.values; \
} while (false)

#define READ_BYTE()     (*ip++)
#define READ_SHORT()    (ip += 2, (uint16_t)(((uint16_t)ip[-2] << 8) | ip[-1]))
#define READ_CONSTANT() (constants[READ_BYTE()])
#define READ_STRING()   JUST_AS_STRING(READ_CONSTANT())
#define PUSH(v)         just_vm_push_fast(vm, t, (v))

#if defined(__GNUC__) || defined(__clang__)
    static const void* const dispatch_table[] = {
        [OP_CONSTANT]          = &&L_OP_CONSTANT,
        [OP_CONSTANT_LONG]     = &&L_OP_CONSTANT_LONG,
        [OP_NIL]               = &&L_OP_NIL,
        [OP_TRUE]              = &&L_OP_TRUE,
        [OP_FALSE]             = &&L_OP_FALSE,
        [OP_POP]               = &&L_OP_POP,
        [OP_DUP]               = &&L_OP_DUP,
        [OP_DUP2]              = &&L_OP_DUP2,
        [OP_GET_LOCAL]         = &&L_OP_GET_LOCAL,
        [OP_SET_LOCAL]         = &&L_OP_SET_LOCAL,
        [OP_GET_UPVALUE]       = &&L_OP_GET_UPVALUE,
        [OP_SET_UPVALUE]       = &&L_OP_SET_UPVALUE,
        [OP_GET_MODULE]        = &&L_OP_GET_MODULE,
        [OP_GET_MODULE_OPT]    = &&L_OP_GET_MODULE_OPT,
        [OP_SET_MODULE]        = &&L_OP_SET_MODULE,
        [OP_ASSIGN_MODULE]     = &&L_OP_ASSIGN_MODULE,
        [OP_EXPORT_PUBLIC]     = &&L_OP_EXPORT_PUBLIC,
        [OP_MAKE_READONLY]     = &&L_OP_MAKE_READONLY,
        [OP_MAKE_ENUM]         = &&L_OP_MAKE_ENUM,
        [OP_NEW_TABLE]         = &&L_OP_NEW_TABLE,
        [OP_INIT_FIELD]        = &&L_OP_INIT_FIELD,
        [OP_APPEND_ARRAY]      = &&L_OP_APPEND_ARRAY,
        [OP_SPREAD_ARRAY]      = &&L_OP_SPREAD_ARRAY,
        [OP_SPREAD_TABLE]      = &&L_OP_SPREAD_TABLE,
        [OP_GET_TABLE]         = &&L_OP_GET_TABLE,
        [OP_SET_TABLE]         = &&L_OP_SET_TABLE,
        [OP_ADD]               = &&L_OP_ADD,
        [OP_SUB]               = &&L_OP_SUB,
        [OP_MUL]               = &&L_OP_MUL,
        [OP_DIV]               = &&L_OP_DIV,
        [OP_MOD]               = &&L_OP_MOD,
        [OP_NEGATE]            = &&L_OP_NEGATE,
        [OP_NOT]               = &&L_OP_NOT,
        [OP_LEN]               = &&L_OP_LEN,
        [OP_CONCAT]            = &&L_OP_CONCAT,
        [OP_BAND]              = &&L_OP_BAND,
        [OP_BOR]               = &&L_OP_BOR,
        [OP_BXOR]              = &&L_OP_BXOR,
        [OP_BNOT]              = &&L_OP_BNOT,
        [OP_SHL]               = &&L_OP_SHL,
        [OP_SHR]               = &&L_OP_SHR,
        [OP_EQUAL]             = &&L_OP_EQUAL,
        [OP_NOT_EQUAL]         = &&L_OP_NOT_EQUAL,
        [OP_LESS]              = &&L_OP_LESS,
        [OP_LESS_EQUAL]        = &&L_OP_LESS_EQUAL,
        [OP_GREATER]           = &&L_OP_GREATER,
        [OP_GREATER_EQUAL]     = &&L_OP_GREATER_EQUAL,
        [OP_JUMP]              = &&L_OP_JUMP,
        [OP_JUMP_IF_FALSE]     = &&L_OP_JUMP_IF_FALSE,
        [OP_JUMP_IF_TRUE]      = &&L_OP_JUMP_IF_TRUE,
        [OP_LOOP]              = &&L_OP_LOOP,
        [OP_FORPREP]           = &&L_OP_FORPREP,
        [OP_FORLOOP]           = &&L_OP_FORLOOP,
        [OP_CLOSURE]           = &&L_OP_CLOSURE,
        [OP_CLOSE_UPVALUE]     = &&L_OP_CLOSE_UPVALUE,
        [OP_REGISTER_OVERLOAD] = &&L_OP_REGISTER_OVERLOAD,
        [OP_DEFINE_METHOD]     = &&L_OP_DEFINE_METHOD,
        [OP_GET_METHOD]        = &&L_OP_GET_METHOD,
        [OP_PREP_ITER]         = &&L_OP_PREP_ITER,
        [OP_CALL]              = &&L_OP_CALL,
        [OP_CALL_NAMED]        = &&L_OP_CALL_NAMED,
        [OP_CALL_SPREAD]       = &&L_OP_CALL_SPREAD,
        [OP_RETURN]            = &&L_OP_RETURN,
    };
#define VM_LOOP_BEGIN() DISPATCH();
#define VM_LOOP_END()
#define TARGET(op)      L_##op:
#define DISPATCH()      goto *dispatch_table[*ip++]
#else
#define VM_LOOP_BEGIN() for (;;) { switch ((JustOpCode)READ_BYTE()) {
#define VM_LOOP_END()   } }
#define TARGET(op)      case op:
#define DISPATCH()      break
#endif

#define BINARY_NUM_OP(op, mm_tag, label)                                         \
    do {                                                                         \
        JustValue b = just_vm_stack_pop(t);                                      \
        JustValue a = just_vm_stack_pop(t);                                      \
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {                            \
            PUSH(JUST_NUMBER(JUST_AS_NUMBER(a) op JUST_AS_NUMBER(b)));           \
        } else {                                                                 \
            SYNC_FRAME();                                                        \
            if (!just_vm_try_binary_mm(vm, a, b, mm_tag, label)) {               \
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR; \
            }                                                                    \
            LOAD_FRAME();                                                        \
        }                                                                        \
    } while (false)

#define BINARY_BIT_OP(op, mm_tag, label)                                         \
    do {                                                                         \
        JustValue b = just_vm_stack_pop(t);                                      \
        JustValue a = just_vm_stack_pop(t);                                      \
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {                            \
            int64_t ia = (int64_t)JUST_AS_NUMBER(a);                             \
            int64_t ib = (int64_t)JUST_AS_NUMBER(b);                             \
            PUSH(JUST_NUMBER((double)(ia op ib)));                               \
        } else {                                                                 \
            SYNC_FRAME();                                                        \
            if (!just_vm_try_binary_mm(vm, a, b, mm_tag, label)) {               \
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR; \
            }                                                                    \
            LOAD_FRAME();                                                        \
        }                                                                        \
    } while (false)

    VM_LOOP_BEGIN()

    TARGET(OP_CONSTANT) {
        PUSH(READ_CONSTANT());
        DISPATCH();
    }
    TARGET(OP_CONSTANT_LONG) {
        uint16_t idx = READ_SHORT();
        PUSH(constants[idx]);
        DISPATCH();
    }
    TARGET(OP_NIL)   { PUSH(JUST_NIL()); DISPATCH(); }
    TARGET(OP_TRUE)  { PUSH(JUST_BOOL(true)); DISPATCH(); }
    TARGET(OP_FALSE) { PUSH(JUST_BOOL(false)); DISPATCH(); }
    TARGET(OP_POP)   { (void)just_vm_stack_pop(t); DISPATCH(); }
    TARGET(OP_DUP)   { PUSH(just_vm_stack_peek(t, 0)); DISPATCH(); }
    TARGET(OP_DUP2) {
        JustValue b = just_vm_stack_peek(t, 0);
        JustValue a = just_vm_stack_peek(t, 1);
        PUSH(a);
        PUSH(b);
        DISPATCH();
    }

    TARGET(OP_GET_LOCAL) {
        uint8_t slot = READ_BYTE();
        PUSH(slots[slot]);
        DISPATCH();
    }
    TARGET(OP_SET_LOCAL) {
        uint8_t slot = READ_BYTE();
        slots[slot] = just_vm_stack_peek(t, 0);
        DISPATCH();
    }
    TARGET(OP_GET_UPVALUE) {
        uint8_t slot = READ_BYTE();
        PUSH(*frame->closure->upvalues[slot]->location);
        DISPATCH();
    }
    TARGET(OP_SET_UPVALUE) {
        uint8_t slot = READ_BYTE();
        *frame->closure->upvalues[slot]->location = just_vm_stack_peek(t, 0);
        DISPATCH();
    }
    TARGET(OP_GET_MODULE) {
        JustObjString* name = READ_STRING();
        JustObjTable* env = frame->closure->module_env != nullptr
            ? frame->closure->module_env
            : vm->module_env;
        JustValue val = JUST_NIL();
        if (!just_table_map_get(&env->entries, JUST_OBJ(name), &val) &&
            !just_table_map_get(&vm->builtins->entries, JUST_OBJ(name), &val)) {
            SYNC_FRAME();
            just_vm_runtime_error(vm, "Undefined variable '%s'.", name->chars);
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        PUSH(val);
        DISPATCH();
    }
    TARGET(OP_GET_MODULE_OPT) {
        JustObjString* name = READ_STRING();
        JustObjTable* env = frame->closure->module_env != nullptr
            ? frame->closure->module_env
            : vm->module_env;
        JustValue val = JUST_NIL();
        (void)just_table_map_get(&env->entries, JUST_OBJ(name), &val);
        PUSH(val);
        DISPATCH();
    }
    TARGET(OP_SET_MODULE) {
        JustObjString* name = READ_STRING();
        JustObjTable* env = frame->closure->module_env != nullptr
            ? frame->closure->module_env
            : vm->module_env;
        SYNC_FRAME();
        (void)just_table_map_set_keep_nil(&vm->heap, &env->entries, JUST_OBJ(name), just_vm_stack_peek(t, 0));
        DISPATCH();
    }
    TARGET(OP_ASSIGN_MODULE) {
        JustObjString* name = READ_STRING();
        JustObjTable* env = frame->closure->module_env != nullptr
            ? frame->closure->module_env
            : vm->module_env;
        JustValue existing = JUST_NIL();
        if (!just_table_map_get(&env->entries, JUST_OBJ(name), &existing)) {
            SYNC_FRAME();
            just_vm_runtime_error(
                vm,
                "Undefined variable '%s' (use ':=' to declare a new variable).",
                name->chars
            );
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        SYNC_FRAME();
        (void)just_table_map_set_keep_nil(&vm->heap, &env->entries, JUST_OBJ(name), just_vm_stack_peek(t, 0));
        DISPATCH();
    }
    TARGET(OP_EXPORT_PUBLIC) {
        JustObjString* name = READ_STRING();
        JustObjTable* exports = frame->closure->module_exports != nullptr
            ? frame->closure->module_exports
            : vm->module_exports;
        SYNC_FRAME();
        (void)just_table_map_set_keep_nil(&vm->heap, &exports->entries, JUST_OBJ(name), just_vm_stack_peek(t, 0));
        DISPATCH();
    }
    TARGET(OP_MAKE_READONLY) {
        JustValue top = just_vm_stack_peek(t, 0);
        if (JUST_IS_TABLE(top)) {
            just_table_make_readonly(JUST_AS_TABLE(top));
        }
        DISPATCH();
    }
    TARGET(OP_MAKE_ENUM) {
        JustValue top = just_vm_stack_peek(t, 0);
        if (JUST_IS_TABLE(top)) {
            JustObjTable* tbl = JUST_AS_TABLE(top);
            just_table_set_metatable(tbl, vm->enum_mt);
            just_table_make_readonly(tbl);
        }
        DISPATCH();
    }

    TARGET(OP_NEW_TABLE) {
        SYNC_FRAME();
        JustObjTable* tbl = just_table_new(&vm->heap);
        if (vm->heap.oom_triggered) {
            vm->fatal_error = JUST_INTERPRET_OOM_ERROR;
            just_vm_runtime_error(vm, "Memory limit exceeded (max %zu bytes).", vm->heap.max_memory_bytes);
            return JUST_INTERPRET_OOM_ERROR;
        }
        PUSH(JUST_OBJ(tbl));
        DISPATCH();
    }
    TARGET(OP_INIT_FIELD) {
        JustValue val = just_vm_stack_peek(t, 0);
        JustValue key = just_vm_stack_peek(t, 1);
        JustObjTable* tbl = JUST_AS_TABLE(just_vm_stack_peek(t, 2));
        if (!JUST_IS_NIL(val) && !just_vm_check_table_cap(vm, tbl)) {
            SYNC_FRAME();
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        SYNC_FRAME();
        (void)just_table_rawset(&vm->heap, tbl, key, val);
        (void)just_vm_stack_pop(t);
        (void)just_vm_stack_pop(t);
        DISPATCH();
    }
    TARGET(OP_APPEND_ARRAY) {
        JustValue val = just_vm_stack_peek(t, 0);
        JustObjTable* tbl = JUST_AS_TABLE(just_vm_stack_peek(t, 1));
        if (!JUST_IS_NIL(val) && !just_vm_check_table_cap(vm, tbl)) {
            SYNC_FRAME();
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        SYNC_FRAME();
        double idx = (double)just_table_array_len(tbl);
        (void)just_table_rawset(&vm->heap, tbl, JUST_NUMBER(idx), val);
        (void)just_vm_stack_pop(t);
        DISPATCH();
    }
    TARGET(OP_SPREAD_ARRAY) {
        JustValue src_val = just_vm_stack_peek(t, 0);
        JustObjTable* dst = JUST_AS_TABLE(just_vm_stack_peek(t, 1));
        if (!JUST_IS_TABLE(src_val)) {
            SYNC_FRAME();
            JustObjString* ts = just_vm_typeof(vm, src_val);
            just_vm_runtime_error(vm, "Spread '...' expects a table, got %s.", ts->chars);
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        SYNC_FRAME();
        JustObjTable* src = JUST_AS_TABLE(src_val);
        double dst_idx = (double)just_table_array_len(dst);
        double src_idx = 0.0;
        JustValue elem = JUST_NIL();
        while (just_table_rawget(src, JUST_NUMBER(src_idx), &elem)) {
            if (!just_vm_check_table_cap(vm, dst)) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            (void)just_table_rawset(&vm->heap, dst, JUST_NUMBER(dst_idx), elem);
            dst_idx += 1.0;
            src_idx += 1.0;
        }
        (void)just_vm_stack_pop(t);
        DISPATCH();
    }
    TARGET(OP_SPREAD_TABLE) {
        JustValue src_val = just_vm_stack_peek(t, 0);
        JustObjTable* dst = JUST_AS_TABLE(just_vm_stack_peek(t, 1));
        if (!JUST_IS_TABLE(src_val)) {
            SYNC_FRAME();
            JustObjString* ts = just_vm_typeof(vm, src_val);
            just_vm_runtime_error(vm, "Spread '...' expects a table, got %s.", ts->chars);
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        SYNC_FRAME();
        JustObjTable* src = JUST_AS_TABLE(src_val);
        for (size_t i = 0; i < src->array_capacity; i++) {
            if (!JUST_IS_NIL(src->array[i])) {
                if (!just_vm_check_table_cap(vm, dst)) {
                    return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
                }
                (void)just_table_rawset(&vm->heap, dst, JUST_NUMBER((double)i), src->array[i]);
            }
        }
        for (size_t i = 0; i < src->entries.capacity; i++) {
            JustTableEntry* e = &src->entries.entries[i];
            if (!JUST_IS_NIL(e->key)) {
                if (!just_vm_check_table_cap(vm, dst)) {
                    return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
                }
                (void)just_table_rawset(&vm->heap, dst, e->key, e->value);
            }
        }
        (void)just_vm_stack_pop(t);
        DISPATCH();
    }
    TARGET(OP_GET_TABLE) {
        JustValue key = just_vm_stack_pop(t);
        JustValue obj = just_vm_stack_pop(t);
        // Fast path: raw hit on a plain table (no metatable call needed).
        if (JUST_IS_TABLE(obj)) {
            JustObjTable* tbl = JUST_AS_TABLE(obj);
            JustValue val = JUST_NIL();
            if (just_table_rawget(tbl, key, &val)) {
                PUSH(val);
                DISPATCH();
            }
            if (tbl->metatable == nullptr) {
                PUSH(JUST_NIL());
                DISPATCH();
            }
        }
        SYNC_FRAME();
        just_vm_gc_push_root(vm, obj);
        just_vm_gc_push_root(vm, key);
        JustValue val = JUST_NIL();
        bool ok = just_vm_table_get(vm, obj, key, &val);
        just_vm_gc_pop_roots(vm, 2);
        if (!ok) {
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        LOAD_FRAME();
        PUSH(val);
        DISPATCH();
    }
    TARGET(OP_SET_TABLE) {
        JustValue val = just_vm_stack_peek(t, 0);
        JustValue key = just_vm_stack_peek(t, 1);
        JustValue obj = just_vm_stack_peek(t, 2);
        // Fast path: non-readonly table with no metatable and no entry cap.
        // Keep obj/key/val on stack during rawset so they remain GC-rooted!
        if (JUST_IS_TABLE(obj)) {
            JustObjTable* tbl = JUST_AS_TABLE(obj);
            if (!tbl->is_readonly && tbl->metatable == nullptr && vm->max_table_entries == 0) {
                (void)just_table_rawset(&vm->heap, tbl, key, val);
                t->stack_top -= 2;
                t->stack_top[-1] = val;
                DISPATCH();
            }
        }
        t->stack_top -= 3;
        SYNC_FRAME();
        just_vm_gc_push_root(vm, obj);
        just_vm_gc_push_root(vm, key);
        just_vm_gc_push_root(vm, val);
        bool ok = just_vm_table_set(vm, obj, key, val);
        just_vm_gc_pop_roots(vm, 3);
        if (!ok) {
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        LOAD_FRAME();
        PUSH(val);
        DISPATCH();
    }

    TARGET(OP_ADD) { BINARY_NUM_OP(+, JUST_MM_ADD, "add"); DISPATCH(); }
    TARGET(OP_SUB) { BINARY_NUM_OP(-, JUST_MM_SUB, "subtract"); DISPATCH(); }
    TARGET(OP_MUL) { BINARY_NUM_OP(*, JUST_MM_MUL, "multiply"); DISPATCH(); }
    TARGET(OP_DIV) { BINARY_NUM_OP(/, JUST_MM_DIV, "divide"); DISPATCH(); }
    TARGET(OP_MOD) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
            PUSH(JUST_NUMBER(fmod(JUST_AS_NUMBER(a), JUST_AS_NUMBER(b))));
        } else {
            SYNC_FRAME();
            if (!just_vm_try_binary_mm(vm, a, b, JUST_MM_MOD, "modulo")) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        DISPATCH();
    }
    TARGET(OP_NEGATE) {
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a)) {
            PUSH(JUST_NUMBER(-JUST_AS_NUMBER(a)));
        } else {
            SYNC_FRAME();
            just_vm_gc_push_root(vm, a);
            JustValue mm = JUST_NIL();
            if (just_vm_get_mm(vm, a, JUST_MM_UNM, &mm)) {
                JustValue res = JUST_NIL();
                bool ok = just_vm_call_sync(vm, mm, 1, &a, &res);
                just_vm_gc_pop_roots(vm, 1);
                if (!ok) {
                    return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
                }
                LOAD_FRAME();
                PUSH(res);
            } else {
                JustObjString* ta = just_vm_typeof(vm, a);
                just_vm_runtime_error(vm, "Cannot negate %s.", ta->chars);
                just_vm_gc_pop_roots(vm, 1);
                return JUST_INTERPRET_RUNTIME_ERROR;
            }
        }
        DISPATCH();
    }
    TARGET(OP_NOT) {
        JustValue v = just_vm_stack_pop(t);
        PUSH(JUST_BOOL(just_value_is_falsy(v)));
        DISPATCH();
    }
    TARGET(OP_LEN) {
        JustValue v = just_vm_stack_pop(t);
        if (JUST_IS_STRING(v)) {
            PUSH(JUST_NUMBER((double)JUST_AS_STRING(v)->length));
        } else if (JUST_IS_TABLE(v)) {
            JustObjTable* tbl = JUST_AS_TABLE(v);
            if (tbl->metatable == nullptr) {
                PUSH(JUST_NUMBER((double)just_table_array_len(tbl)));
            } else {
                SYNC_FRAME();
                just_vm_gc_push_root(vm, v);
                JustValue mm = JUST_NIL();
                if (just_vm_get_mm(vm, v, JUST_MM_LEN, &mm)) {
                    JustValue res = JUST_NIL();
                    bool ok = just_vm_call_sync(vm, mm, 1, &v, &res);
                    just_vm_gc_pop_roots(vm, 1);
                    if (!ok) {
                        return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    LOAD_FRAME();
                    PUSH(res);
                } else {
                    just_vm_gc_pop_roots(vm, 1);
                    PUSH(JUST_NUMBER((double)just_table_array_len(tbl)));
                }
            }
        } else {
            SYNC_FRAME();
            JustObjString* tv = just_vm_typeof(vm, v);
            just_vm_runtime_error(vm, "Attempt to get length of %s.", tv->chars);
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        DISPATCH();
    }
    TARGET(OP_CONCAT) {
        SYNC_FRAME();
        if (!just_vm_concat_values(vm)) {
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        LOAD_FRAME();
        DISPATCH();
    }

    TARGET(OP_BAND) { BINARY_BIT_OP(&, JUST_MM_BAND, "bitwise-and"); DISPATCH(); }
    TARGET(OP_BOR)  { BINARY_BIT_OP(|, JUST_MM_BOR, "bitwise-or"); DISPATCH(); }
    TARGET(OP_BXOR) { BINARY_BIT_OP(^, JUST_MM_BXOR, "bitwise-xor"); DISPATCH(); }
    TARGET(OP_BNOT) {
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a)) {
            int64_t ia = (int64_t)JUST_AS_NUMBER(a);
            PUSH(JUST_NUMBER((double)(~ia)));
        } else {
            SYNC_FRAME();
            just_vm_gc_push_root(vm, a);
            JustValue mm = JUST_NIL();
            if (just_vm_get_mm(vm, a, JUST_MM_BNOT, &mm)) {
                JustValue res = JUST_NIL();
                bool ok = just_vm_call_sync(vm, mm, 1, &a, &res);
                just_vm_gc_pop_roots(vm, 1);
                if (!ok) {
                    return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
                }
                LOAD_FRAME();
                PUSH(res);
            } else {
                JustObjString* ta = just_vm_typeof(vm, a);
                just_vm_runtime_error(vm, "Cannot bitwise-not %s.", ta->chars);
                just_vm_gc_pop_roots(vm, 1);
                return JUST_INTERPRET_RUNTIME_ERROR;
            }
        }
        DISPATCH();
    }
    TARGET(OP_SHL) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
            int64_t shift = (int64_t)JUST_AS_NUMBER(b);
            uint64_t ua = (uint64_t)(int64_t)JUST_AS_NUMBER(a);
            uint64_t res = (shift < 0 || shift >= 64) ? 0u : (ua << (unsigned)shift);
            PUSH(JUST_NUMBER((double)(int64_t)res));
        } else {
            SYNC_FRAME();
            if (!just_vm_try_binary_mm(vm, a, b, JUST_MM_SHL, "shift-left")) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        DISPATCH();
    }
    TARGET(OP_SHR) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
            int64_t shift = (int64_t)JUST_AS_NUMBER(b);
            int64_t ia = (int64_t)JUST_AS_NUMBER(a);
            int64_t res = (shift < 0 || shift >= 64) ? (ia < 0 ? -1 : 0) : (ia >> (unsigned)shift);
            PUSH(JUST_NUMBER((double)res));
        } else {
            SYNC_FRAME();
            if (!just_vm_try_binary_mm(vm, a, b, JUST_MM_SHR, "shift-right")) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        DISPATCH();
    }

    TARGET(OP_EQUAL) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        bool eq = just_values_equal(a, b);
        if (!eq && ((JUST_IS_TABLE(a) && JUST_IS_TABLE(b)) ||
                    (JUST_IS_USERDATA(a) && JUST_IS_USERDATA(b)))) {
            JustValue mm = JUST_NIL();
            if (just_vm_get_binary_mm(vm, a, b, JUST_MM_EQ, &mm)) {
                SYNC_FRAME();
                just_vm_gc_push_root(vm, a);
                just_vm_gc_push_root(vm, b);
                JustValue args[2] = { a, b };
                JustValue res = JUST_NIL();
                bool ok = just_vm_call_sync(vm, mm, 2, args, &res);
                just_vm_gc_pop_roots(vm, 2);
                if (!ok) {
                    return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
                }
                LOAD_FRAME();
                eq = !just_value_is_falsy(res);
            }
        }
        PUSH(JUST_BOOL(eq));
        DISPATCH();
    }
    TARGET(OP_NOT_EQUAL) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        bool eq = just_values_equal(a, b);
        if (!eq && ((JUST_IS_TABLE(a) && JUST_IS_TABLE(b)) ||
                    (JUST_IS_USERDATA(a) && JUST_IS_USERDATA(b)))) {
            JustValue mm = JUST_NIL();
            if (just_vm_get_binary_mm(vm, a, b, JUST_MM_EQ, &mm)) {
                SYNC_FRAME();
                just_vm_gc_push_root(vm, a);
                just_vm_gc_push_root(vm, b);
                JustValue args[2] = { a, b };
                JustValue res = JUST_NIL();
                bool ok = just_vm_call_sync(vm, mm, 2, args, &res);
                just_vm_gc_pop_roots(vm, 2);
                if (!ok) {
                    return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
                }
                LOAD_FRAME();
                eq = !just_value_is_falsy(res);
            }
        }
        PUSH(JUST_BOOL(!eq));
        DISPATCH();
    }
    TARGET(OP_LESS) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
            PUSH(JUST_BOOL(JUST_AS_NUMBER(a) < JUST_AS_NUMBER(b)));
        } else {
            SYNC_FRAME();
            if (!just_vm_try_binary_mm(vm, a, b, JUST_MM_LT, "compare")) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        DISPATCH();
    }
    TARGET(OP_LESS_EQUAL) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
            PUSH(JUST_BOOL(JUST_AS_NUMBER(a) <= JUST_AS_NUMBER(b)));
        } else {
            SYNC_FRAME();
            if (!just_vm_try_binary_mm(vm, a, b, JUST_MM_LE, "compare")) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        DISPATCH();
    }
    TARGET(OP_GREATER) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
            PUSH(JUST_BOOL(JUST_AS_NUMBER(a) > JUST_AS_NUMBER(b)));
        } else {
            SYNC_FRAME();
            // a > b  <=>  b < a (__lt)
            if (!just_vm_try_binary_mm(vm, b, a, JUST_MM_LT, "compare")) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        DISPATCH();
    }
    TARGET(OP_GREATER_EQUAL) {
        JustValue b = just_vm_stack_pop(t);
        JustValue a = just_vm_stack_pop(t);
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
            PUSH(JUST_BOOL(JUST_AS_NUMBER(a) >= JUST_AS_NUMBER(b)));
        } else {
            SYNC_FRAME();
            // a >= b  <=>  b <= a (__le)
            if (!just_vm_try_binary_mm(vm, b, a, JUST_MM_LE, "compare")) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        DISPATCH();
    }

    TARGET(OP_JUMP) {
        uint16_t offset = READ_SHORT();
        ip += offset;
        DISPATCH();
    }
    TARGET(OP_JUMP_IF_FALSE) {
        uint16_t offset = READ_SHORT();
        if (just_value_is_falsy(just_vm_stack_peek(t, 0))) {
            ip += offset;
        }
        DISPATCH();
    }
    TARGET(OP_JUMP_IF_TRUE) {
        uint16_t offset = READ_SHORT();
        if (!just_value_is_falsy(just_vm_stack_peek(t, 0))) {
            ip += offset;
        }
        DISPATCH();
    }
    TARGET(OP_LOOP) {
        if (!just_vm_check_limits_fast(vm)) {
            SYNC_FRAME();
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        uint16_t offset = READ_SHORT();
        ip -= offset;
        DISPATCH();
    }
    TARGET(OP_FORPREP) {
        uint8_t base = READ_BYTE();
        uint16_t jump = READ_SHORT();
        JustValue v_idx = slots[base];
        JustValue v_limit = slots[base + 1];
        JustValue v_step = slots[base + 2];
        if (!JUST_IS_NUMBER(v_idx) || !JUST_IS_NUMBER(v_limit) || !JUST_IS_NUMBER(v_step)) {
            SYNC_FRAME();
            just_vm_runtime_error(vm, "Numeric 'for' start, limit, and step must be numbers.");
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        double idx = JUST_AS_NUMBER(v_idx);
        double limit = JUST_AS_NUMBER(v_limit);
        double step = JUST_AS_NUMBER(v_step);
        if (step < 0.0 ? (idx < limit) : (idx > limit)) {
            ip += jump;
        } else {
            slots[base + 3] = v_idx;
        }
        DISPATCH();
    }
    TARGET(OP_FORLOOP) {
        if (!just_vm_check_limits_fast(vm)) {
            SYNC_FRAME();
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        uint8_t base = READ_BYTE();
        uint16_t offset = READ_SHORT();
        if (t->open_upvalues != nullptr) {
            just_vm_close_upvalues(t, &slots[base + 3]);
        }
        double step = JUST_AS_NUMBER(slots[base + 2]);
        double idx = JUST_AS_NUMBER(slots[base]) + step;
        double limit = JUST_AS_NUMBER(slots[base + 1]);
        if (step < 0.0 ? (idx >= limit) : (idx <= limit)) {
            JustValue next = JUST_NUMBER(idx);
            slots[base] = next;
            slots[base + 3] = next;
            ip -= offset;
        }
        DISPATCH();
    }

    TARGET(OP_CLOSURE) {
        JustObjFunction* fn = JUST_AS_FUNCTION(READ_CONSTANT());
        SYNC_FRAME();
        JustObjClosure* closure = just_closure_new(&vm->heap, fn);
        closure->module_env = frame->closure->module_env;
        closure->module_exports = frame->closure->module_exports;
        closure->module_dir = frame->closure->module_dir;
        PUSH(JUST_OBJ(closure));
        for (uint16_t i = 0; i < closure->upvalue_count; i++) {
            uint8_t is_local = READ_BYTE();
            uint8_t index = READ_BYTE();
            if (is_local) {
                closure->upvalues[i] = just_vm_capture_upvalue(vm, slots + index);
            } else {
                closure->upvalues[i] = frame->closure->upvalues[index];
            }
        }
        DISPATCH();
    }
    TARGET(OP_CLOSE_UPVALUE) {
        just_vm_close_upvalues(t, t->stack_top - 1);
        (void)just_vm_stack_pop(t);
        DISPATCH();
    }
    TARGET(OP_REGISTER_OVERLOAD) {
        JustValue cls_val = just_vm_stack_peek(t, 0);
        JustValue cur_val = just_vm_stack_peek(t, 1);
        if (!JUST_IS_CLOSURE(cls_val)) {
            SYNC_FRAME();
            just_vm_runtime_error(vm, "Internal error: function target is not a closure.");
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        SYNC_FRAME();
        vm->heap.gc_suppress_depth++;
        JustValue combined = JUST_NIL();
        bool ok = combine_function_value(vm, cur_val, JUST_AS_CLOSURE(cls_val), &combined);
        vm->heap.gc_suppress_depth--;
        if (!ok) {
            return JUST_INTERPRET_RUNTIME_ERROR;
        }
        (void)just_vm_stack_pop(t);
        t->stack_top[-1] = combined;
        DISPATCH();
    }
    TARGET(OP_DEFINE_METHOD) {
        JustValue cls_val = just_vm_stack_pop(t);
        JustValue key_val = just_vm_stack_pop(t);
        JustValue obj_val = just_vm_stack_pop(t);
        SYNC_FRAME();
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
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        LOAD_FRAME();
        DISPATCH();
    }
    TARGET(OP_GET_METHOD) {
        JustObjString* name = READ_STRING();
        JustValue obj = just_vm_stack_peek(t, 0);
        JustValue method = JUST_NIL();
        bool found_fast = false;
        if (JUST_IS_TABLE(obj)) {
            JustObjTable* tbl = JUST_AS_TABLE(obj);
            if (just_table_map_get(&tbl->entries, JUST_OBJ(name), &method)) {
                found_fast = true;
            } else if (tbl->metatable != nullptr) {
                JustValue idx_mm = JUST_NIL();
                if (just_table_map_get(&tbl->metatable->entries, JUST_OBJ(vm->mm_keys[JUST_MM_INDEX]), &idx_mm) &&
                    JUST_IS_TABLE(idx_mm) &&
                    just_table_map_get(&JUST_AS_TABLE(idx_mm)->entries, JUST_OBJ(name), &method)) {
                    found_fast = true;
                }
            }
        }
        if (!found_fast) {
            SYNC_FRAME();
            if (!just_vm_table_get(vm, obj, JUST_OBJ(name), &method)) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
        }
        if (t->stack_top < t->stack + t->stack_capacity) {
            JustValue receiver = t->stack_top[-1];
            t->stack_top[-1] = method;
            *t->stack_top++ = receiver;
        } else {
            SYNC_FRAME();
            just_vm_gc_push_root(vm, method);
            just_vm_stack_ensure(vm, 1);
            just_vm_gc_pop_roots(vm, 1);
            LOAD_FRAME();
            JustValue receiver = t->stack_top[-1];
            t->stack_top[-1] = method;
            *t->stack_top++ = receiver;
        }
        DISPATCH();
    }
    TARGET(OP_PREP_ITER) {
        JustValue iter_val = just_vm_stack_peek(t, 0);
        JustValue mm = JUST_NIL();
        if (just_vm_get_mm(vm, iter_val, JUST_MM_ITER, &mm)) {
            SYNC_FRAME();
            JustValue res = JUST_NIL();
            if (!just_vm_call_sync(vm, mm, 1, &iter_val, &res)) {
                return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
            }
            LOAD_FRAME();
            t->stack_top[-1] = res;
            DISPATCH();
        }
        if (JUST_IS_TABLE(iter_val) && !just_vm_get_mm(vm, iter_val, JUST_MM_CALL, &mm)) {
            SYNC_FRAME();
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
        DISPATCH();
    }
    TARGET(OP_CALL) {
        if (!just_vm_check_limits_fast(vm)) {
            SYNC_FRAME();
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        uint8_t arg_count = READ_BYTE();
        uint8_t expected = READ_BYTE();
        JustValue callee = just_vm_stack_peek(t, arg_count);
        if (JUST_IS_CLOSURE(callee)) {
            JustObjClosure* cls = JUST_AS_CLOSURE(callee);
            JustObjFunction* fn = cls->function;
            if (!fn->is_variadic && arg_count == fn->arity &&
                t->frame_count < vm->max_call_depth && t->frame_count < JUST_FRAMES_MAX) {
                frame->ip = ip;
                frame = &t->frames[t->frame_count++];
                frame->closure = cls;
                ip = fn->chunk.code;
                slots = t->stack_top - arg_count - 1;
                frame->slots = slots;
                frame->expected_results = expected;
                constants = fn->chunk.constants.values;
                DISPATCH();
            }
        }
        SYNC_FRAME();
        if (!just_vm_call_value_depth(vm, callee, arg_count, expected, 0)) {
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        if (vm->yield_requested) {
            return JUST_INTERPRET_OK;
        }
        LOAD_FRAME();
        DISPATCH();
    }
    TARGET(OP_CALL_NAMED) {
        if (!just_vm_check_limits_fast(vm)) {
            SYNC_FRAME();
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        uint8_t pos_count = READ_BYTE();
        uint8_t named_count = READ_BYTE();
        uint8_t expected = READ_BYTE();
        size_t total_slots = (size_t)pos_count + 2u * (size_t)named_count;
        SYNC_FRAME();
        if (!just_vm_call_value_named_depth(
                vm, just_vm_stack_peek(t, total_slots), pos_count, named_count, expected, 0)) {
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        if (vm->yield_requested) {
            return JUST_INTERPRET_OK;
        }
        LOAD_FRAME();
        DISPATCH();
    }
    TARGET(OP_CALL_SPREAD) {
        if (!just_vm_check_limits_fast(vm)) {
            SYNC_FRAME();
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        uint8_t prefix_count = READ_BYTE();
        uint8_t named_count = READ_BYTE();
        uint8_t expected = READ_BYTE();
        size_t named_slots = 2u * (size_t)named_count;

        SYNC_FRAME();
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
        size_t spread_n = just_table_array_len(args_tbl);
        if ((size_t)prefix_count + spread_n > 255u) {
            vm->heap.gc_suppress_depth--;
            just_vm_runtime_error(vm, "Too many arguments in spread call (max 255).");
            return JUST_INTERPRET_RUNTIME_ERROR;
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
            return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
        }
        if (vm->yield_requested) {
            return JUST_INTERPRET_OK;
        }
        LOAD_FRAME();
        DISPATCH();
    }
    TARGET(OP_RETURN) {
        uint8_t ret_count = READ_BYTE();
        JustValue* ret_base = t->stack_top - ret_count;

        if (t->open_upvalues != nullptr) {
            just_vm_close_upvalues(t, slots);
        }

        uint8_t expected = frame->expected_results;
        JustValue* frame_slots = slots;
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

        if (expected == 1 && ret_count == 1) {
            JustValue rv = ret_base[0];
            t->stack_top = frame_slots;
            *t->stack_top++ = rv;
        } else {
            JustValue temp[32];
            uint8_t copy_n = ret_count < expected ? ret_count : expected;
            if (copy_n > 32) copy_n = 32;
            for (uint8_t i = 0; i < copy_n; i++) {
                temp[i] = ret_base[i];
            }
            t->stack_top = frame_slots;
            for (uint8_t i = 0; i < expected; i++) {
                PUSH(i < copy_n ? temp[i] : JUST_NIL());
            }
        }

        if (t->frame_count == stop_frame_count) {
            return JUST_INTERPRET_OK;
        }

        LOAD_FRAME();
        DISPATCH();
    }

    VM_LOOP_END()

#undef SYNC_FRAME
#undef LOAD_FRAME
#undef READ_BYTE
#undef READ_SHORT
#undef READ_CONSTANT
#undef READ_STRING
#undef PUSH
#undef VM_LOOP_BEGIN
#undef VM_LOOP_END
#undef TARGET
#undef DISPATCH
#undef BINARY_NUM_OP
#undef BINARY_BIT_OP
}

#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
