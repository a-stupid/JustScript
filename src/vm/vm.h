#ifndef JUST_VM_H
#define JUST_VM_H

#include "chunk.h"
#include "common.h"
#include "memory.h"
#include "object.h"
#include "value.h"

enum : size_t {
    JUST_FRAMES_MAX = 256,
};

typedef enum : uint8_t {
    JUST_INTERPRET_OK = 0,
    JUST_INTERPRET_COMPILE_ERROR,
    JUST_INTERPRET_RUNTIME_ERROR,
} JustInterpretResult;

typedef struct {
    JustObjClosure* closure;
    const uint8_t* ip;
    JustValue* slots;
    uint8_t expected_results;
} JustCallFrame;

typedef enum : uint8_t {
    JUST_THREAD_SUSPENDED = 0,
    JUST_THREAD_RUNNING,
    JUST_THREAD_NORMAL,
    JUST_THREAD_DEAD,
} JustThreadStatus;

enum : size_t {
    JUST_YIELD_VALUES_MAX = 32,
};

typedef struct JustObjThread {
    JustObj obj;
    JustValue* stack;
    JustValue* stack_top;
    size_t stack_capacity;
    JustCallFrame frames[JUST_FRAMES_MAX];
    size_t frame_count;
    JustObjUpvalue* open_upvalues;
    JustThreadStatus status;
    bool started;
    JustValue entry_fn;
    uint8_t yield_expected;
    uint8_t yield_count;
    JustValue yield_values[JUST_YIELD_VALUES_MAX];
} JustObjThread;

typedef struct {
    JustObjThread* thread;
    uint8_t arg_count;
    JustValue args[JUST_YIELD_VALUES_MAX];
} JustReadyTask;

typedef struct {
    JustObjThread* thread;
    double wake_time;
    double start_time;
    bool is_wait; // true: pass (now - start_time) on resume; false: pass args
    uint8_t arg_count;
    JustValue args[JUST_YIELD_VALUES_MAX];
} JustTimerTask;

enum : size_t {
    JUST_TEMP_ROOTS_MAX = 64,
};

struct JustVM {
    JustHeap heap;
    JustObjThread* main_thread;
    JustObjThread* current_thread;
    JustObjTable* builtins;
    JustObjTable* module_env;
    JustObjTable* module_exports;
    JustObjTable* modules;         // canonical path -> export table (or loading_sentinel)
    JustObjTable* loading_sentinel;
    JustObjString* project_root;   // base directory for self/... and bare packages
    JustObjTable* pairs_mt;
    JustObjTable* ipairs_mt;
    JustObjTable* enum_mt;
    JustObjTable* string_mt;
    JustObjTable* number_mt;
    JustObjTable* cli_args;
    JustObjTable* coro_wrap_mt;
    JustObjString* gc_key_str;
    uint64_t rng_state[4];
    JustValue temp_roots[JUST_TEMP_ROOTS_MAX];
    size_t temp_root_count;
    int pcall_depth;
    bool yield_requested;
    JustValue error_value;
    char error_message[256];
    // Cooperative task scheduler (std/task)
    JustReadyTask* ready_queue;
    size_t ready_count;
    size_t ready_capacity;
    JustTimerTask* timer_queue;
    size_t timer_count;
    size_t timer_capacity;
};

void just_vm_init(JustVM* vm);
void just_vm_free(JustVM* vm);

void just_vm_set_project_root(JustVM* vm, const char* root_dir);
void just_vm_set_args(JustVM* vm, int argc, char** argv);

void just_vm_gc_push_root(JustVM* vm, JustValue value);
void just_vm_gc_pop_roots(JustVM* vm, size_t count);

void just_vm_push(JustVM* vm, JustValue value);
void just_vm_runtime_error(JustVM* vm, const char* fmt, ...);
void just_vm_define_native(JustVM* vm, const char* name, JustNativeFn function);

// Coroutine & task scheduler API
[[nodiscard]] JustObjThread* just_vm_thread_create(JustVM* vm, JustValue entry_fn);
[[nodiscard]] bool just_vm_thread_resume(
    JustVM* vm,
    JustObjThread* co,
    int arg_count,
    const JustValue* args,
    int* out_result_count,
    JustValue* out_results
);
[[nodiscard]] int just_vm_thread_yield(JustVM* vm, int arg_count, const JustValue* args);
void just_vm_task_defer(JustVM* vm, JustObjThread* co, int arg_count, const JustValue* args);
void just_vm_task_delay(JustVM* vm, double seconds, JustObjThread* co, int arg_count, const JustValue* args, bool is_wait);
void just_vm_task_cancel(JustVM* vm, JustObjThread* co);
void just_vm_run_scheduler(JustVM* vm);
[[nodiscard]] double just_vm_monotonic_seconds(void);

[[nodiscard]] bool just_vm_call_sync(
    JustVM* vm,
    JustValue callee,
    uint8_t arg_count,
    const JustValue* args,
    JustValue* out_result
);

[[nodiscard]] JustObjString* just_vm_tostring(JustVM* vm, JustValue value);
[[nodiscard]] JustObjString* just_vm_typeof(JustVM* vm, JustValue value);

[[nodiscard]] JustInterpretResult just_vm_execute_function(
    JustVM* vm,
    JustObjFunction* script_fn,
    const char* module_dir,
    JustValue* out_result
);

[[nodiscard]] JustInterpretResult just_vm_interpret(
    JustVM* vm,
    const char* source,
    JustValue* out_result
);

[[nodiscard]] JustInterpretResult just_vm_interpret_file(
    JustVM* vm,
    const char* file_path,
    JustValue* out_result
);

[[nodiscard]] bool just_vm_run_module_source(
    JustVM* vm,
    const char* source,
    const char* module_dir,
    JustValue* out_export
);

#endif // JUST_VM_H
