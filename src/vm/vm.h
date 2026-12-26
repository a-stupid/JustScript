#ifndef JUST_VM_H
#define JUST_VM_H

#include "chunk.h"
#include "common.h"
#include "memory.h"
#include "object.h"
#include "value.h"

#include <stdatomic.h>

enum : size_t {
    JUST_FRAMES_MAX = 256,
};

typedef enum : uint8_t {
    JUST_INTERPRET_OK = 0,
    JUST_INTERPRET_COMPILE_ERROR,
    JUST_INTERPRET_RUNTIME_ERROR,
    JUST_INTERPRET_OOM_ERROR,
    JUST_INTERPRET_TIMEOUT_ERROR,
    JUST_INTERPRET_INTERRUPTED,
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

typedef struct {
    JustObjString* name;
    JustObjTable* metatable;
    JustUserdataDestructor destructor;
} JustRegisteredType;

typedef struct {
    JustValue value;
    bool in_use;
} JustRefSlot;

typedef enum : uint8_t {
    JUST_MM_INDEX = 0,
    JUST_MM_NEWINDEX,
    JUST_MM_ADD,
    JUST_MM_SUB,
    JUST_MM_MUL,
    JUST_MM_DIV,
    JUST_MM_MOD,
    JUST_MM_UNM,
    JUST_MM_LEN,
    JUST_MM_CONCAT,
    JUST_MM_BAND,
    JUST_MM_BOR,
    JUST_MM_BXOR,
    JUST_MM_BNOT,
    JUST_MM_SHL,
    JUST_MM_SHR,
    JUST_MM_EQ,
    JUST_MM_LT,
    JUST_MM_LE,
    JUST_MM_CALL,
    JUST_MM_TOSTRING,
    JUST_MM_TYPE,
    JUST_MM_ITER,
    JUST_MM_METATABLE,
    JUST_MM_GC,
    JUST_MM_MODE,
    JUST_MM_COUNT,
} JustMMTag;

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
    JustObjString* mode_key_str;
    JustObjString* mm_keys[JUST_MM_COUNT];
    uint64_t rng_state[4];
    JustValue temp_roots[JUST_TEMP_ROOTS_MAX];
    size_t temp_root_count;
    int pcall_depth;
    bool yield_requested;
    JustInterpretResult fatal_error;
    JustValue error_value;
    char error_message[2048];
    // Cooperative task scheduler (std/task)
    JustReadyTask* ready_queue;
    size_t ready_count;
    size_t ready_capacity;
    JustTimerTask* timer_queue;
    size_t timer_count;
    size_t timer_capacity;
    // Embedding API: registered userdata types & GC-pinned handles
    JustRegisteredType* userdata_types;
    size_t userdata_type_count;
    size_t userdata_type_capacity;
    JustRefSlot* refs;
    size_t ref_capacity;
    // Sandbox capabilities & host callbacks
    bool allow_io;
    bool allow_os_env;
    bool allow_require_fs;
    bool readonly_builtins;
    bool enforce_path_jail;
    void (*on_print)(void* userdata, const char* text, size_t len);
    bool (*on_require)(void* userdata, const char* specifier, char** out_source);
    void* host_userdata;
    // Execution safety limits (0 = unlimited)
    uint64_t max_instructions;
    uint64_t instruction_count;
    double timeout_seconds;
    double exec_deadline;
    _Atomic bool interrupt_requested;
    size_t max_string_length;
    size_t max_table_entries;
    size_t max_call_depth;
    size_t max_tasks;
    double max_wait_seconds;
};

void just_vm_init(JustVM* vm);
void just_vm_free(JustVM* vm);
void just_vm_reset_exec_budget(JustVM* vm);
[[nodiscard]] bool just_vm_check_limits(JustVM* vm);
[[nodiscard]] bool just_vm_check_table_cap(JustVM* vm, const JustObjTable* tbl);
[[nodiscard]] bool just_vm_check_string_cap(JustVM* vm, size_t length);

void just_vm_set_project_root(JustVM* vm, const char* root_dir);
void just_vm_set_args(JustVM* vm, int argc, char** argv);

void just_vm_gc_push_root(JustVM* vm, JustValue value);
void just_vm_gc_pop_roots(JustVM* vm, size_t count);

void just_vm_push(JustVM* vm, JustValue value);
void just_vm_runtime_error(JustVM* vm, const char* fmt, ...);
[[nodiscard]] int just_vm_frame_line(const JustCallFrame* frame);
size_t just_vm_format_traceback_buf(
    const JustObjThread* thread,
    const char* message,
    int start_level,
    char* out_buf,
    size_t out_size
);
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
    const char* source_name,
    const char* module_dir,
    JustValue* out_export
);

#endif // JUST_VM_H
