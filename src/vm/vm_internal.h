#ifndef JUST_VM_INTERNAL_H
#define JUST_VM_INTERNAL_H

#include "vm.h"

enum : size_t {
    JUST_INITIAL_STACK_CAPACITY = 512,
};

// Thread, stack & upvalue helpers (vm.c)
[[nodiscard]] JustObjThread* just_vm_thread_alloc(JustHeap* heap);
void just_vm_stack_ensure(JustVM* vm, size_t extra);
[[nodiscard]] JustObjUpvalue* just_vm_capture_upvalue(JustVM* vm, JustValue* local);
void just_vm_close_upvalues(JustObjThread* t, JustValue* last);

static inline JustValue just_vm_stack_pop(JustObjThread* t) {
    return *(--t->stack_top);
}

static inline JustValue just_vm_stack_peek(const JustObjThread* t, size_t distance) {
    return t->stack_top[-1 - (ptrdiff_t)distance];
}

// Call machinery (vm.c)
[[nodiscard]] bool just_vm_call_closure(
    JustVM* vm,
    JustObjClosure* closure,
    uint8_t arg_count,
    uint8_t expected_results
);
[[nodiscard]] bool just_vm_call_value_depth(
    JustVM* vm,
    JustValue callee,
    uint8_t arg_count,
    uint8_t expected_results,
    int depth
);
[[nodiscard]] bool just_vm_call_value_named_depth(
    JustVM* vm,
    JustValue callee,
    uint8_t pos_count,
    uint8_t named_count,
    uint8_t expected_results,
    int depth
);

// Metamethods & table dispatch (vm_meta.c)
[[nodiscard]] bool just_vm_get_metamethod(JustVM* vm, JustValue value, const char* name, JustValue* out_mm);
[[nodiscard]] bool just_vm_get_binary_metamethod(
    JustVM* vm,
    JustValue a,
    JustValue b,
    const char* name,
    JustValue* out_mm
);
[[nodiscard]] bool just_vm_table_get(JustVM* vm, JustValue target, JustValue key, JustValue* out_val);
[[nodiscard]] bool just_vm_table_set(JustVM* vm, JustValue target, JustValue key, JustValue value);
[[nodiscard]] bool just_vm_concat_values(JustVM* vm);
[[nodiscard]] bool just_vm_try_binary_mm(
    JustVM* vm,
    JustValue a,
    JustValue b,
    const char* mm_name,
    const char* op_label
);

// Built-in global functions registration (vm_builtins.c)
void just_vm_register_builtins(JustVM* vm);

// Bytecode dispatch loop (vm_exec.c)
[[nodiscard]] JustInterpretResult just_vm_run_until(
    JustVM* vm,
    size_t stop_frame_count,
    JustValue* out_result
);

#endif // JUST_VM_INTERNAL_H
