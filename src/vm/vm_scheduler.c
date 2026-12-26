#define _POSIX_C_SOURCE 200809L

#include "vm_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

double just_vm_monotonic_seconds(void) {
#ifdef _WIN32
    LARGE_INTEGER freq, counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

void just_vm_task_defer(JustVM* vm, JustObjThread* co, int arg_count, const JustValue* args) {
    if (vm->ready_count == vm->ready_capacity) {
        size_t new_cap = vm->ready_capacity < 8 ? 8 : vm->ready_capacity * 2;
        JustReadyTask* next = (JustReadyTask*)realloc(vm->ready_queue, sizeof(JustReadyTask) * new_cap);
        if (next == nullptr) {
            vm->heap.oom_triggered = true;
            vm->fatal_error = JUST_INTERPRET_OOM_ERROR;
            just_vm_runtime_error(vm, "Out of memory in task scheduler.");
            return;
        }
        vm->ready_queue = next;
        vm->ready_capacity = new_cap;
    }

    if (arg_count < 0) arg_count = 0;
    if (arg_count > (int)JUST_YIELD_VALUES_MAX) arg_count = (int)JUST_YIELD_VALUES_MAX;

    JustReadyTask* entry = &vm->ready_queue[vm->ready_count++];
    entry->thread = co;
    entry->arg_count = (uint8_t)arg_count;
    for (int i = 0; i < arg_count; i++) {
        entry->args[i] = args[i];
    }
}

void just_vm_task_delay(
    JustVM* vm,
    double seconds,
    JustObjThread* co,
    int arg_count,
    const JustValue* args,
    bool is_wait
) {
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    if (vm->timer_count == vm->timer_capacity) {
        size_t new_cap = vm->timer_capacity < 8 ? 8 : vm->timer_capacity * 2;
        JustTimerTask* next = (JustTimerTask*)realloc(vm->timer_queue, sizeof(JustTimerTask) * new_cap);
        if (next == nullptr) {
            vm->heap.oom_triggered = true;
            vm->fatal_error = JUST_INTERPRET_OOM_ERROR;
            just_vm_runtime_error(vm, "Out of memory in task scheduler.");
            return;
        }
        vm->timer_queue = next;
        vm->timer_capacity = new_cap;
    }

    if (arg_count < 0) arg_count = 0;
    if (arg_count > (int)JUST_YIELD_VALUES_MAX) arg_count = (int)JUST_YIELD_VALUES_MAX;

    double now = just_vm_monotonic_seconds();
    JustTimerTask* entry = &vm->timer_queue[vm->timer_count++];
    entry->thread = co;
    entry->start_time = now;
    entry->wake_time = now + seconds;
    entry->is_wait = is_wait;
    entry->arg_count = (uint8_t)arg_count;
    for (int i = 0; i < arg_count; i++) {
        entry->args[i] = args[i];
    }
}

void just_vm_task_cancel(JustVM* vm, JustObjThread* co) {
    if (co == nullptr || co == vm->main_thread) {
        return;
    }
    just_vm_close_upvalues(co, co->stack);
    co->stack_top = co->stack;
    co->frame_count = 0;
    co->status = JUST_THREAD_DEAD;
    co->yield_count = 0;

    // Remove from ready queue
    size_t w = 0;
    for (size_t i = 0; i < vm->ready_count; i++) {
        if (vm->ready_queue[i].thread != co) {
            vm->ready_queue[w++] = vm->ready_queue[i];
        }
    }
    vm->ready_count = w;

    // Remove from timer queue
    w = 0;
    for (size_t i = 0; i < vm->timer_count; i++) {
        if (vm->timer_queue[i].thread != co) {
            vm->timer_queue[w++] = vm->timer_queue[i];
        }
    }
    vm->timer_count = w;
}

static void scheduler_promote_expired_timers(JustVM* vm) {
    double now = just_vm_monotonic_seconds();
    size_t i = 0;
    while (i < vm->timer_count) {
        if (vm->timer_queue[i].wake_time <= now) {
            JustTimerTask t = vm->timer_queue[i];
            memmove(&vm->timer_queue[i], &vm->timer_queue[i + 1],
                    sizeof(JustTimerTask) * (vm->timer_count - i - 1));
            vm->timer_count--;

            if (t.thread->status == JUST_THREAD_SUSPENDED) {
                if (t.is_wait) {
                    JustValue elapsed = JUST_NUMBER(now - t.start_time);
                    just_vm_task_defer(vm, t.thread, 1, &elapsed);
                } else {
                    just_vm_task_defer(vm, t.thread, (int)t.arg_count, t.args);
                }
            }
        } else {
            i++;
        }
    }
}

void just_vm_run_scheduler(JustVM* vm) {
    while ((vm->ready_count > 0 || vm->timer_count > 0) && vm->fatal_error == JUST_INTERPRET_OK) {
        if (!just_vm_check_limits(vm)) {
            break;
        }
        scheduler_promote_expired_timers(vm);

        if (vm->ready_count > 0) {
            JustReadyTask task = vm->ready_queue[0];
            memmove(&vm->ready_queue[0], &vm->ready_queue[1],
                    sizeof(JustReadyTask) * (vm->ready_count - 1));
            vm->ready_count--;

            if (task.thread->status == JUST_THREAD_SUSPENDED) {
                JustValue results[JUST_YIELD_VALUES_MAX];
                int res_count = 0;
                (void)just_vm_thread_resume(vm, task.thread, (int)task.arg_count, task.args,
                                            &res_count, results);
            }
            continue;
        }

        if (vm->timer_count > 0) {
            double min_wake = vm->timer_queue[0].wake_time;
            for (size_t i = 1; i < vm->timer_count; i++) {
                if (vm->timer_queue[i].wake_time < min_wake) {
                    min_wake = vm->timer_queue[i].wake_time;
                }
            }
            double now = just_vm_monotonic_seconds();
            if (vm->timeout_seconds > 0.0 && now >= vm->exec_deadline) {
                vm->fatal_error = JUST_INTERPRET_TIMEOUT_ERROR;
                just_vm_runtime_error(vm, "Execution timeout exceeded.");
                break;
            }
            double dt = min_wake - now;
            if (vm->timeout_seconds > 0.0 && now + dt > vm->exec_deadline) {
                dt = vm->exec_deadline - now;
            }
            if (dt > 0.0) {
#ifdef _WIN32
                DWORD ms = (DWORD)(dt * 1000.0);
                if (ms == 0) ms = 1;
                Sleep(ms);
#else
                struct timespec req;
                req.tv_sec = (time_t)dt;
                req.tv_nsec = (long)((dt - (double)req.tv_sec) * 1e9);
                if (req.tv_nsec < 0) req.tv_nsec = 0;
                if (req.tv_nsec >= 1000000000L) req.tv_nsec = 999999999L;
                nanosleep(&req, nullptr);
#endif
            }
        }
    }
}
