#define _POSIX_C_SOURCE 200809L

#include "stdlib_internal.h"

#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static JustObjThread* task_coerce_thread(JustVM* vm, JustValue val, const char* fn_name) {
    if (JUST_IS_THREAD(val)) {
        return JUST_AS_THREAD(val);
    }
    if (JUST_IS_CLOSURE(val) || JUST_IS_NATIVE(val)) {
        return just_vm_thread_create(vm, val);
    }
    just_vm_runtime_error(vm, "task.%s expects a function or thread.", fn_name);
    return nullptr;
}

static bool task_check_quota(JustVM* vm) {
    if (vm->max_tasks > 0 && (vm->ready_count + vm->timer_count) >= vm->max_tasks) {
        just_vm_runtime_error(vm, "Task scheduler limit exceeded (max %zu tasks).", vm->max_tasks);
        return false;
    }
    return true;
}

static int task_spawn(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1) {
        just_vm_runtime_error(vm, "task.spawn expects a function or thread.");
        return -1;
    }
    if (!task_check_quota(vm)) {
        return -1;
    }
    JustObjThread* co = task_coerce_thread(vm, args[0], "spawn");
    if (co == nullptr) {
        return -1;
    }
    just_vm_gc_push_root(vm, JUST_OBJ(co));
    JustValue results[JUST_YIELD_VALUES_MAX];
    int res_count = 0;
    (void)just_vm_thread_resume(vm, co, arg_count - 1, args + 1, &res_count, results);
    just_vm_gc_pop_roots(vm, 1);

    just_vm_push(vm, JUST_OBJ(co));
    return 1;
}

static int task_defer(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1) {
        just_vm_runtime_error(vm, "task.defer expects a function or thread.");
        return -1;
    }
    if (!task_check_quota(vm)) {
        return -1;
    }
    JustObjThread* co = task_coerce_thread(vm, args[0], "defer");
    if (co == nullptr) {
        return -1;
    }
    just_vm_task_defer(vm, co, arg_count - 1, args + 1);
    just_vm_push(vm, JUST_OBJ(co));
    return 1;
}

static int task_wait(JustVM* vm, int arg_count, JustValue* args) {
    double secs = 0.0;
    if (arg_count >= 1 && !JUST_IS_NIL(args[0])) {
        if (!JUST_IS_NUMBER(args[0])) {
            just_vm_runtime_error(vm, "task.wait expects a number or nil.");
            return -1;
        }
        secs = JUST_AS_NUMBER(args[0]);
        if (secs < 0.0) secs = 0.0;
    }
    if (vm->max_wait_seconds > 0.0 && secs > vm->max_wait_seconds) {
        just_vm_runtime_error(vm, "task.wait duration exceeds sandbox limit (max %.3gs).", vm->max_wait_seconds);
        return -1;
    }

    if (vm->current_thread == vm->main_thread) {
        double start = just_vm_monotonic_seconds();
        if (secs > 0.0) {
#ifdef _WIN32
            DWORD ms = (DWORD)(secs * 1000.0);
            if (ms == 0) ms = 1;
            Sleep(ms);
#else
            struct timespec req;
            req.tv_sec = (time_t)secs;
            req.tv_nsec = (long)((secs - (double)req.tv_sec) * 1e9);
            if (req.tv_nsec < 0) req.tv_nsec = 0;
            if (req.tv_nsec >= 1000000000L) req.tv_nsec = 999999999L;
            nanosleep(&req, nullptr);
#endif
        }
        double elapsed = just_vm_monotonic_seconds() - start;
        just_vm_push(vm, JUST_NUMBER(elapsed));
        return 1;
    }

    if (!task_check_quota(vm)) {
        return -1;
    }
    just_vm_task_delay(vm, secs, vm->current_thread, 0, nullptr, true);
    return just_vm_thread_yield(vm, 0, nullptr);
}

static int task_delay(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 2 || !JUST_IS_NUMBER(args[0])) {
        just_vm_runtime_error(vm, "task.delay expects (seconds, function_or_thread, ...).");
        return -1;
    }
    double secs = JUST_AS_NUMBER(args[0]);
    if (vm->max_wait_seconds > 0.0 && secs > vm->max_wait_seconds) {
        just_vm_runtime_error(vm, "task.delay duration exceeds sandbox limit (max %.3gs).", vm->max_wait_seconds);
        return -1;
    }
    if (!task_check_quota(vm)) {
        return -1;
    }
    JustObjThread* co = task_coerce_thread(vm, args[1], "delay");
    if (co == nullptr) {
        return -1;
    }
    just_vm_task_delay(vm, secs, co, arg_count - 2, args + 2, false);
    just_vm_push(vm, JUST_OBJ(co));
    return 1;
}

static int task_cancel(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_THREAD(args[0])) {
        just_vm_runtime_error(vm, "task.cancel expects a thread.");
        return -1;
    }
    just_vm_task_cancel(vm, JUST_AS_THREAD(args[0]));
    just_vm_push(vm, JUST_NIL());
    return 1;
}

JustObjTable* just_build_std_task(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, t, "spawn", task_spawn);
    just_stdlib_set_fn(vm, t, "defer", task_defer);
    just_stdlib_set_fn(vm, t, "wait", task_wait);
    just_stdlib_set_fn(vm, t, "delay", task_delay);
    just_stdlib_set_fn(vm, t, "cancel", task_cancel);
    just_table_make_readonly(t);
    return t;
}
