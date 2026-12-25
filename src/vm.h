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

typedef struct JustObjThread {
    JustObj obj;
    JustValue* stack;
    JustValue* stack_top;
    size_t stack_capacity;
    JustCallFrame frames[JUST_FRAMES_MAX];
    size_t frame_count;
    JustObjUpvalue* open_upvalues;
} JustObjThread;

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
    JustObjString* gc_key_str;
    JustValue temp_roots[JUST_TEMP_ROOTS_MAX];
    size_t temp_root_count;
    int pcall_depth;
    JustValue error_value;
    char error_message[256];
};

void just_vm_init(JustVM* vm);
void just_vm_free(JustVM* vm);

void just_vm_set_project_root(JustVM* vm, const char* root_dir);

void just_vm_gc_push_root(JustVM* vm, JustValue value);
void just_vm_gc_pop_roots(JustVM* vm, size_t count);

void just_vm_push(JustVM* vm, JustValue value);
void just_vm_runtime_error(JustVM* vm, const char* fmt, ...);
void just_vm_define_native(JustVM* vm, const char* name, JustNativeFn function);

[[nodiscard]] bool just_vm_call_sync(
    JustVM* vm,
    JustValue callee,
    uint8_t arg_count,
    const JustValue* args,
    JustValue* out_result
);

[[nodiscard]] JustObjString* just_vm_tostring(JustVM* vm, JustValue value);
[[nodiscard]] JustObjString* just_vm_typeof(JustVM* vm, JustValue value);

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
