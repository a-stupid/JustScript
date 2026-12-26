#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "vm.h"

int main(void) {
    printf("Running Milestone 6 Error Handling (pcall/xpcall) & Module System (require) tests:\n");

    JustVM vm;
    just_vm_init(&vm);
    just_vm_set_project_root(&vm, "tests/modules");

    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret_file(&vm, "tests/modules/main.jus", &res);
    if (status != JUST_INTERPRET_OK) {
        fprintf(stderr, "[FAIL] tests/modules/main.jus -> %s\n", vm.error_message);
        just_vm_free(&vm);
        return 1;
    }

    assert(JUST_IS_STRING(res) && strcmp(JUST_AS_CSTRING(res), "ok-m6") == 0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);

    // Multi-file stack trace check: require("./vec") and trigger an error inside a nested call
    {
        JustVM vm2;
        just_vm_init(&vm2);
        just_vm_set_project_root(&vm2, "tests/modules");
        const char* err_src =
            "vec := require('./vec')\n"
            "function trigger_fail() {\n"
            "    v := vec.Vec(1, 2)\n"
            "    return v + 123\n" // triggers error in vec.jus __add or binary op
            "}\n"
            "function wrapper() {\n"
            "    return trigger_fail()\n"
            "}\n"
            "wrapper()\n";
        JustValue out2 = JUST_NIL();
        JustInterpretResult st2 = just_vm_interpret(&vm2, err_src, &out2);
        assert(st2 == JUST_INTERPRET_RUNTIME_ERROR);
        assert(strstr(vm2.error_message, "stack traceback:") != nullptr);
        assert(strstr(vm2.error_message, "vec.jus") != nullptr);
        assert(strstr(vm2.error_message, "in function 'trigger_fail'") != nullptr);
        assert(strstr(vm2.error_message, "in function 'wrapper'") != nullptr);
        assert(strstr(vm2.error_message, "in <script>") != nullptr);
        just_vm_free(&vm2);
        assert(vm2.heap.bytes_allocated == 0);
    }

    printf("  [ok] std/* (math, string, table, io, os, debug)\n");
    printf("  [ok] require('./vec'), require('self/core'), require('mini_json'), explicit return\n");
    printf("  [ok] module caching, self/ init.jus guard, circular require detection\n");
    printf("  [ok] error(), pcall(), xpcall(), multi-file stack traceback\n");
    printf("[PASS] All Milestone 6 Module & Error Handling tests passed (C23).\n");
    return 0;
}
