#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "vm.h"

static void run_script_ok(const char* src, const char* label) {
    JustVM vm;
    just_vm_init(&vm);
    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret(&vm, src, &res);
    if (status != JUST_INTERPRET_OK) {
        fprintf(stderr, "[FAIL] %s: %s\n", label, vm.error_message);
        just_vm_free(&vm);
        assert(false);
    }
    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_coroutine_generator_and_status(void) {
    const char* src =
        "coroutine = require(\"std/coroutine\")\n"
        "assert(type(coroutine) == \"table\")\n"
        "co = coroutine.create(function(start) {\n"
        "    local cur, is_main = coroutine.running()\n"
        "    assert(is_main == false)\n"
        "    assert(type(cur) == \"thread\")\n"
        "    assert(coroutine.status(cur) == \"running\")\n"
        "    local i = start\n"
        "    while (i < start + 3) {\n"
        "        local bonus = coroutine.yield(i, i * 10)\n"
        "        if (bonus != nil) {\n"
        "            i += bonus\n"
        "        } else {\n"
        "            i += 1\n"
        "        }\n"
        "    }\n"
        "    return \"done\", 99\n"
        "})\n"
        "assert(type(co) == \"thread\")\n"
        "assert(coroutine.status(co) == \"suspended\")\n"
        "local main_co, main_flag = coroutine.running()\n"
        "assert(main_flag == true)\n"
        "assert(coroutine.status(main_co) == \"running\")\n"
        "local ok1, v1, t1 = coroutine.resume(co, 10)\n"
        "assert(ok1 == true && v1 == 10 && t1 == 100)\n"
        "assert(coroutine.status(co) == \"suspended\")\n"
        "local ok2, v2, t2 = coroutine.resume(co)\n"
        "assert(ok2 == true && v2 == 11 && t2 == 110)\n"
        "local ok3, v3, t3 = coroutine.resume(co, 1)\n"
        "assert(ok3 == true && v3 == 12 && t3 == 120)\n"
        "local ok4, v4, t4 = coroutine.resume(co)\n"
        "assert(ok4 == true && v4 == \"done\" && t4 == 99)\n"
        "assert(coroutine.status(co) == \"dead\")\n"
        "local ok5, err5 = coroutine.resume(co)\n"
        "assert(ok5 == false && type(err5) == \"string\")\n";
    run_script_ok(src, "coroutine generator & status");
    printf("  [ok] coroutine create/resume/yield/status/running\n");
}

static void test_coroutine_stackful_nested_and_wrap(void) {
    const char* src =
        "coroutine = require(\"std/coroutine\")\n"
        "function deep_yield(x) {\n"
        "    return coroutine.yield(x + 1)\n"
        "}\n"
        "function mid(x) {\n"
        "    return deep_yield(x * 2)\n"
        "}\n"
        "co = coroutine.create(function(v) {\n"
        "    local a = mid(v)\n"
        "    return a + 5\n"
        "})\n"
        "local ok1, y1 = coroutine.resume(co, 10)\n"
        "assert(ok1 == true && y1 == 21)\n"
        "local ok2, r2 = coroutine.resume(co, 100)\n"
        "assert(ok2 == true && r2 == 105)\n"
        "\n"
        "// Nested coroutine: outer is 'normal' while inner runs\n"
        "local outer_ref = nil\n"
        "inner = coroutine.create(function() {\n"
        "    assert(coroutine.status(outer_ref) == \"normal\")\n"
        "    return 77\n"
        "})\n"
        "outer = coroutine.create(function() {\n"
        "    local ok, val = coroutine.resume(inner)\n"
        "    assert(ok == true && val == 77)\n"
        "    return val + 1\n"
        "})\n"
        "outer_ref = outer\n"
        "local ok_o, val_o = coroutine.resume(outer)\n"
        "assert(ok_o == true && val_o == 78)\n"
        "\n"
        "// coroutine.wrap\n"
        "function range(from, to) {\n"
        "    return coroutine.wrap(function() {\n"
        "        for i = from, to {\n"
        "            coroutine.yield(i)\n"
        "        }\n"
        "    })\n"
        "}\n"
        "next_num = range(1, 3)\n"
        "assert(next_num() == 1)\n"
        "assert(next_num() == 2)\n"
        "assert(next_num() == 3)\n"
        "assert(next_num() == nil)\n"
        "\n"
        "// Error inside coroutine\n"
        "bad = coroutine.create(function() {\n"
        "    error(\"boom\")\n"
        "})\n"
        "local ok_b, err_b = coroutine.resume(bad)\n"
        "assert(ok_b == false && err_b == \"boom\")\n"
        "assert(coroutine.status(bad) == \"dead\")\n"
        "\n"
        "// Yield from main thread fails under pcall\n"
        "local ok_y, err_y = pcall(function() { coroutine.yield(1) })\n"
        "assert(ok_y == false)\n";
    run_script_ok(src, "coroutine stackful, nested, wrap, errors");
    printf("  [ok] stackful nested yield, normal status, wrap & error handling\n");
}

static void test_task_scheduler(void) {
    const char* src =
        "task = require(\"std/task\")\n"
        "coroutine = require(\"std/coroutine\")\n"
        "log = []\n"
        "local n = 0\n"
        "function push(msg) {\n"
        "    n += 1\n"
        "    log[n] = msg\n"
        "}\n"
        "\n"
        "// task.defer runs after immediate main code\n"
        "task.defer(function(tag) {\n"
        "    push(\"defer:\" .. tag)\n"
        "}, \"A\")\n"
        "\n"
        "// task.spawn runs immediately until first task.wait\n"
        "worker = task.spawn(function(name) {\n"
        "    for i = 1, 5 {\n"
        "        push(name .. \":\" .. i)\n"
        "        local dt = task.wait(0.02)\n"
        "        assert(dt >= 0.01)\n"
        "    }\n"
        "}, \"W\")\n"
        "\n"
        "push(\"main\")\n"
        "\n"
        "// Cancel worker after ~0.03s (after 2 ticks: W:1 at 0s, W:2 at 0.02s)\n"
        "task.delay(0.03, function() {\n"
        "    push(\"cancel\")\n"
        "    task.cancel(worker)\n"
        "    assert(coroutine.status(worker) == \"dead\")\n"
        "})\n"
        "\n"
        "// Force GC while tasks are queued in ready & timer queues\n"
        "collectgarbage()\n"
        "\n"
        "// Final verification task after everything finishes\n"
        "task.delay(0.06, function() {\n"
        "    assert(log[1] == \"W:1\")\n"
        "    assert(log[2] == \"main\")\n"
        "    assert(log[3] == \"defer:A\")\n"
        "    assert(log[4] == \"W:2\")\n"
        "    assert(log[5] == \"cancel\")\n"
        "    assert(n == 5)\n"
        "})\n";
    run_script_ok(src, "task scheduler spawn/defer/wait/delay/cancel");
    printf("  [ok] task.spawn, task.defer, task.wait, task.delay, task.cancel & GC roots\n");
}

int main(void) {
    printf("Running Milestone 7 Coroutine & Task Scheduler tests:\n");
    test_coroutine_generator_and_status();
    test_coroutine_stackful_nested_and_wrap();
    test_task_scheduler();
    printf("[PASS] All Milestone 7 Coroutine & Task tests passed (C23).\n");
    return 0;
}
