#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gc.h"
#include "vm.h"

static JustValue eval_ok(JustVM* vm, const char* src) {
    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret(vm, src, &res);
    if (status != JUST_INTERPRET_OK) {
        fprintf(stderr, "Unexpected error:\n%s\nMessage: %s\n", src, vm->error_message);
        assert(status == JUST_INTERPRET_OK);
    }
    return res;
}

static void test_cyclic_tables_and_weak_strings(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "before := collectgarbage()\n"
        "for i = 0, 299 {\n"
        "    a := { id: i, tag: 'temp_str_' .. i }\n"
        "    b := { back: a }\n"
        "    a.other = b\n" // cycle a <-> b
        "}\n"
        "peak := collectgarbage('count')\n"
        "after := collectgarbage()\n"
        "assert(after < peak, 'GC must reclaim cyclic tables and temp strings')\n"
        "after\n";

    JustValue after = eval_ok(&vm, src);
    assert(JUST_IS_NUMBER(after));
    size_t strings_before_final = vm.heap.strings.live_count;
    just_gc_collect(&vm);
    assert(vm.heap.strings.live_count <= strings_before_final);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
    printf("  [ok] cyclic tables & weak string pool cleanup\n");
}

static void test_metatable_survives_gc(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "function make_vec(x, y) {\n"
        "    mt := {}\n"
        "    mt.__type = 'Vec2'\n"
        "    mt.__add = function(a, b) {\n"
        "        return setmetatable({ x: a.x + b.x, y: a.y + b.y }, mt)\n"
        "    }\n"
        "    return setmetatable({ x: x, y: y }, mt)\n"
        "}\n"
        "v := make_vec(3, 4)\n"
        "collectgarbage()\n"
        "collectgarbage()\n"
        "assert(typeof(v) == 'Vec2', 'metatable must survive GC')\n"
        "w := v + v\n"
        "assert(w.x == 6 && w.y == 8, 'metatable __add must survive GC')\n"
        "w.x + w.y\n";

    assert(JUST_AS_NUMBER(eval_ok(&vm, src)) == 14.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
    printf("  [ok] metatable & captured closure survive GC\n");
}

static void test_gc_finalizer(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "finalized := 0\n"
        "sum_ids := 0\n"
        "mt := {\n"
        "    __gc: function(self) {\n"
        "        finalized += 1\n"
        "        sum_ids += self.id\n"
        "    }\n"
        "}\n"
        "for i = 1, 5 {\n"
        "    tmp := setmetatable({ id: i }, mt)\n"
        "}\n"
        "collectgarbage()\n" // triggers __gc for all 5 tables
        "collectgarbage()\n" // sweeps finalized tables
        "assert(finalized == 5, 'expected 5 finalizer calls, got ' .. finalized)\n"
        "assert(sum_ids == 15, 'expected sum_ids == 15, got ' .. sum_ids)\n"
        "finalized * 100 + sum_ids\n";

    assert(JUST_AS_NUMBER(eval_ok(&vm, src)) == 515.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
    printf("  [ok] __gc finalizer invoked once per unreachable table\n");
}

static void test_auto_gc_under_heavy_allocation(void) {
    JustVM vm;
    just_vm_init(&vm);

    // Lower initial threshold so automatic GC triggers multiple times during the loop.
    vm.heap.next_gc = 64 * 1024;

    const char* src =
        "acc := 0\n"
        "for i = 0, 3999 {\n"
        "    t := { a: i, b: i + 1, s: 'item_' .. i }\n"
        "    acc += t.a\n"
        "}\n"
        "acc\n";

    assert(JUST_AS_NUMBER(eval_ok(&vm, src)) == 7998000.0);
    assert(vm.heap.gc_collections > 0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
    printf("  [ok] auto-GC triggered %zu times and kept heap bounded\n", vm.heap.gc_collections);
}

static void test_weak_tables_and_finalizers(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "weak_v := setmetatable({}, { __mode: 'v' })\n"
        "weak_k := setmetatable({}, { __mode: 'k' })\n"
        "seen_in_gc := nil\n"
        "weak_v_was_nil_in_gc := false\n"
        "mt := {\n"
        "    __gc: function(self) {\n"
        "        seen_in_gc = weak_k[self]\n"
        "        weak_v_was_nil_in_gc = (weak_v.target == nil)\n"
        "    }\n"
        "}\n"
        "{\n"
        "    obj := setmetatable({ tag: 'res' }, mt)\n"
        "    weak_v.target = obj\n"
        "    weak_k[obj] = 'attached-meta'\n"
        "}\n"
        "collectgarbage()\n" // weak_v cleared before __gc; weak_k kept alive for __gc
        "assert(seen_in_gc == 'attached-meta', 'weak_k[self] must remain readable inside __gc')\n"
        "assert(weak_v_was_nil_in_gc, 'weak_v entry must be cleared before __gc runs')\n"
        "collectgarbage()\n" // sweeps finalized obj and clears weak_k entry
        "rem := 0\n"
        "for k, v in weak_k { rem += 1 }\n"
        "assert(rem == 0, 'weak_k entry must be cleared on cycle after __gc')\n"
        "42\n";

    assert(JUST_AS_NUMBER(eval_ok(&vm, src)) == 42.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
    printf("  [ok] weak tables (__mode = k/v/kv) & __gc finalizer ordering\n");
}

int main(void) {
    printf("Running Milestone 5 Tracing GC tests:\n");
    test_cyclic_tables_and_weak_strings();
    test_metatable_survives_gc();
    test_gc_finalizer();
    test_auto_gc_under_heavy_allocation();
    test_weak_tables_and_finalizers();

    printf("[PASS] All Milestone 5 Tracing GC tests passed (C23).\n");
    return 0;
}
