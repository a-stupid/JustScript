#include "vm_internal.h"

#include <stdio.h>

JustObjThread* just_vm_thread_create(JustVM* vm, JustValue entry_fn) {
    vm->heap.gc_suppress_depth++;
    JustObjThread* co = just_vm_thread_alloc(&vm->heap);
    co->entry_fn = entry_fn;
    co->status = JUST_THREAD_SUSPENDED;
    co->started = false;
    vm->heap.gc_suppress_depth--;
    return co;
}

bool just_vm_thread_resume(
    JustVM* vm,
    JustObjThread* co,
    int arg_count,
    const JustValue* args,
    int* out_result_count,
    JustValue* out_results
) {
    if (co->status == JUST_THREAD_DEAD) {
        snprintf(vm->error_message, sizeof(vm->error_message), "cannot resume dead coroutine");
        vm->error_value = JUST_NIL();
        return false;
    }
    if (co->status != JUST_THREAD_SUSPENDED) {
        snprintf(vm->error_message, sizeof(vm->error_message), "cannot resume non-suspended coroutine");
        vm->error_value = JUST_NIL();
        return false;
    }

    if (arg_count < 0) {
        arg_count = 0;
    }
    if (arg_count > (int)JUST_YIELD_VALUES_MAX) {
        arg_count = (int)JUST_YIELD_VALUES_MAX;
    }

    JustObjThread* prev_thread = vm->current_thread;
    JustThreadStatus prev_status = prev_thread->status;
    size_t saved_temp_roots = vm->temp_root_count;

    // Keep `co` rooted while it runs so GC cannot collect it if caller holds no other ref.
    just_vm_gc_push_root(vm, JUST_OBJ(co));

    prev_thread->status = JUST_THREAD_NORMAL;
    co->status = JUST_THREAD_RUNNING;
    co->yield_count = 0;
    vm->current_thread = co;
    vm->yield_requested = false;
    vm->error_value = JUST_NIL();
    vm->error_message[0] = '\0';
    vm->pcall_depth++;

    JustInterpretResult status = JUST_INTERPRET_OK;
    if (!co->started) {
        co->started = true;
        co->stack_top = co->stack;
        co->frame_count = 0;
        co->open_upvalues = nullptr;

        just_vm_push(vm, co->entry_fn);
        for (int i = 0; i < arg_count; i++) {
            just_vm_push(vm, args[i]);
        }

        if (!just_vm_call_value_depth(vm, co->entry_fn, (uint8_t)arg_count, 1, 0)) {
            status = JUST_INTERPRET_RUNTIME_ERROR;
        } else if (vm->yield_requested) {
            status = JUST_INTERPRET_OK;
        } else if (co->frame_count == 0) {
            // Entry function was a native that completed synchronously.
            JustValue res = just_vm_stack_pop(co);
            co->yield_values[0] = res;
            co->yield_count = 1;
            status = JUST_INTERPRET_OK;
        } else {
            status = just_vm_run_until(vm, 0, nullptr);
        }
    } else {
        // Resuming from a previous coroutine.yield(): push resume args as yield's return values.
        for (uint8_t i = 0; i < co->yield_expected; i++) {
            just_vm_push(vm, (int)i < arg_count ? args[i] : JUST_NIL());
        }
        status = just_vm_run_until(vm, 0, nullptr);
    }

    vm->pcall_depth--;
    vm->current_thread = prev_thread;
    prev_thread->status = prev_status;
    vm->temp_root_count = saved_temp_roots;

    if (status != JUST_INTERPRET_OK) {
        just_vm_close_upvalues(co, co->stack);
        co->stack_top = co->stack;
        co->frame_count = 0;
        co->status = JUST_THREAD_DEAD;
        co->yield_count = 0;
        return false;
    }

    if (vm->yield_requested) {
        vm->yield_requested = false;
        co->status = JUST_THREAD_SUSPENDED;
    } else {
        co->status = JUST_THREAD_DEAD;
    }

    int count = (int)co->yield_count;
    if (out_results != nullptr) {
        for (int i = 0; i < count; i++) {
            out_results[i] = co->yield_values[i];
        }
    }
    if (out_result_count != nullptr) {
        *out_result_count = count;
    }
    co->yield_count = 0;
    return true;
}

int just_vm_thread_yield(JustVM* vm, int arg_count, const JustValue* args) {
    JustObjThread* t = vm->current_thread;
    if (t == vm->main_thread) {
        just_vm_runtime_error(vm, "attempt to yield from outside a coroutine");
        return -1;
    }
    if (arg_count < 0) {
        arg_count = 0;
    }
    if (arg_count > (int)JUST_YIELD_VALUES_MAX) {
        arg_count = (int)JUST_YIELD_VALUES_MAX;
    }
    t->yield_count = (uint8_t)arg_count;
    for (int i = 0; i < arg_count; i++) {
        t->yield_values[i] = args[i];
    }
    t->status = JUST_THREAD_SUSPENDED;
    vm->yield_requested = true;
    return 0;
}
