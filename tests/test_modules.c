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

    printf("  [ok] std/* (math, string, table, io, os)\n");
    printf("  [ok] require('./vec'), require('self/core'), require('mini_json'), explicit return\n");
    printf("  [ok] module caching, self/ init.jus guard, circular require detection\n");
    printf("  [ok] error(), pcall(), xpcall()\n");
    printf("[PASS] All Milestone 6 Module & Error Handling tests passed (C23).\n");
    return 0;
}
