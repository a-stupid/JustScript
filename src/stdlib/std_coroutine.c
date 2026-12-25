#include "stdlib_internal.h"

static int coro_create(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || (!JUST_IS_CLOSURE(args[0]) && !JUST_IS_NATIVE(args[0]))) {
        just_vm_runtime_error(vm, "coroutine.create expects a function.");
        return -1;
    }
    JustObjThread* co = just_vm_thread_create(vm, args[0]);
    just_vm_push(vm, JUST_OBJ(co));
    return 1;
}

static int coro_resume(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_THREAD(args[0])) {
        just_vm_runtime_error(vm, "coroutine.resume expects a thread as first argument.");
        return -1;
    }
    JustObjThread* co = JUST_AS_THREAD(args[0]);
    JustValue results[JUST_YIELD_VALUES_MAX];
    int res_count = 0;
    bool ok = just_vm_thread_resume(vm, co, arg_count - 1, args + 1, &res_count, results);
    if (!ok) {
        JustValue err = !JUST_IS_NIL(vm->error_value)
            ? vm->error_value
            : JUST_OBJ(just_string_from_cstr(&vm->heap, vm->error_message));
        vm->error_value = JUST_NIL();
        vm->error_message[0] = '\0';
        just_vm_push(vm, JUST_BOOL(false));
        just_vm_push(vm, err);
        return 2;
    }
    vm->heap.gc_suppress_depth++;
    just_vm_push(vm, JUST_BOOL(true));
    for (int i = 0; i < res_count; i++) {
        just_vm_push(vm, results[i]);
    }
    vm->heap.gc_suppress_depth--;
    return 1 + res_count;
}

static int coro_yield(JustVM* vm, int arg_count, JustValue* args) {
    return just_vm_thread_yield(vm, arg_count, args);
}

static int coro_status(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_THREAD(args[0])) {
        just_vm_runtime_error(vm, "coroutine.status expects a thread.");
        return -1;
    }
    const char* s = "dead";
    switch (JUST_AS_THREAD(args[0])->status) {
        case JUST_THREAD_SUSPENDED: s = "suspended"; break;
        case JUST_THREAD_RUNNING:   s = "running"; break;
        case JUST_THREAD_NORMAL:    s = "normal"; break;
        case JUST_THREAD_DEAD:      s = "dead"; break;
    }
    just_vm_push(vm, JUST_OBJ(just_string_from_cstr(&vm->heap, s)));
    return 1;
}

static int coro_running(JustVM* vm, [[maybe_unused]] int arg_count, [[maybe_unused]] JustValue* args) {
    just_vm_push(vm, JUST_OBJ(vm->current_thread));
    just_vm_push(vm, JUST_BOOL(vm->current_thread == vm->main_thread));
    return 2;
}

static int coro_wrap_call(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "Invalid coroutine wrapper.");
        return -1;
    }
    JustObjString* k_co = just_string_from_cstr(&vm->heap, "co");
    JustValue co_val = JUST_NIL();
    if (!just_table_rawget(JUST_AS_TABLE(args[0]), JUST_OBJ(k_co), &co_val) || !JUST_IS_THREAD(co_val)) {
        just_vm_runtime_error(vm, "Invalid coroutine wrapper state.");
        return -1;
    }
    JustValue results[JUST_YIELD_VALUES_MAX];
    int res_count = 0;
    bool ok = just_vm_thread_resume(vm, JUST_AS_THREAD(co_val), arg_count - 1, args + 1, &res_count, results);
    if (!ok) {
        if (vm->error_message[0] == '\0') {
            just_vm_runtime_error(vm, "coroutine.wrap resume failed.");
        }
        return -1;
    }
    vm->heap.gc_suppress_depth++;
    for (int i = 0; i < res_count; i++) {
        just_vm_push(vm, results[i]);
    }
    vm->heap.gc_suppress_depth--;
    return res_count;
}

static int coro_wrap(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || (!JUST_IS_CLOSURE(args[0]) && !JUST_IS_NATIVE(args[0]))) {
        just_vm_runtime_error(vm, "coroutine.wrap expects a function.");
        return -1;
    }
    vm->heap.gc_suppress_depth++;
    if (vm->coro_wrap_mt == nullptr) {
        JustObjString* k_call = just_string_from_cstr(&vm->heap, "__call");
        vm->coro_wrap_mt = just_table_new(&vm->heap);
        (void)just_table_rawset(&vm->heap, vm->coro_wrap_mt, JUST_OBJ(k_call),
                                JUST_OBJ(just_native_new(&vm->heap, coro_wrap_call, k_call)));
    }
    JustObjThread* co = just_vm_thread_create(vm, args[0]);
    JustObjTable* wrapper = just_table_new(&vm->heap);
    JustObjString* k_co = just_string_from_cstr(&vm->heap, "co");
    (void)just_table_rawset(&vm->heap, wrapper, JUST_OBJ(k_co), JUST_OBJ(co));
    just_table_set_metatable(wrapper, vm->coro_wrap_mt);
    vm->heap.gc_suppress_depth--;

    just_vm_push(vm, JUST_OBJ(wrapper));
    return 1;
}

JustObjTable* just_build_std_coroutine(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, t, "create", coro_create);
    just_stdlib_set_fn(vm, t, "resume", coro_resume);
    just_stdlib_set_fn(vm, t, "yield", coro_yield);
    just_stdlib_set_fn(vm, t, "status", coro_status);
    just_stdlib_set_fn(vm, t, "running", coro_running);
    just_stdlib_set_fn(vm, t, "wrap", coro_wrap);
    just_table_make_readonly(t);
    return t;
}
