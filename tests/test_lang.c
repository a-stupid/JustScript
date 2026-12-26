#include <assert.h>
#include <stdio.h>
#include <string.h>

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

static void expect_compile_error(const char* src) {
    JustVM vm;
    just_vm_init(&vm);
    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret(&vm, src, &res);
    if (status != JUST_INTERPRET_COMPILE_ERROR) {
        fprintf(stderr, "Expected compile error on:\n%s\nGot status=%d\n", src, (int)status);
        assert(status == JUST_INTERPRET_COMPILE_ERROR);
    }
    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_modifiers_and_scoping(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "public const PI = 3.14\n"
        "secret := 10\n"
        "function update_outer() {\n"
        "    secret = 20\n"
        "}\n"
        "function shadow_local() {\n"
        "    secret := 99\n"
        "    return secret\n"
        "}\n"
        "update_outer()\n"
        "s := shadow_local()\n"
        "secret + s\n";

    assert(JUST_AS_NUMBER(eval_ok(&vm, src)) == 119.0);

    // Verify `PI` is exported in module_exports, while `secret` is private!
    JustValue out = JUST_NIL();
    JustObjString* k_pi = just_string_from_cstr(&vm.heap, "PI");
    JustObjString* k_secret = just_string_from_cstr(&vm.heap, "secret");
    assert(just_table_rawget(vm.module_exports, JUST_OBJ(k_pi), &out));
    assert(JUST_AS_NUMBER(out) == 3.14);
    assert(!just_table_rawget(vm.module_exports, JUST_OBJ(k_secret), &out));

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);

    // Compile-time modifier, const, and duplicate := checks.
    expect_compile_error("const x = 1\nx = 2\n");
    expect_compile_error("function f() { const a = 1; a = 2 }\n");
    expect_compile_error("const function f() { return 1 }\nf = 2\n");
    expect_compile_error("function f() { x := 1; x := 2 }\n");
    expect_compile_error("readonly function f() {}\n");
    expect_compile_error("function f() { public x = 1 }\n");
    expect_compile_error("const const x = 1\n");
}

static void test_compound_assignment(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "x := 10\n"
        "x += 5\n"    // 15
        "x -= 3\n"    // 12
        "x *= 2\n"    // 24
        "x /= 4\n"    // 6
        "x %= 4\n"    // 2
        "x <<= 3\n"   // 16
        "x |= 5\n"    // 21
        "x &= 0x0f\n" // 5
        "x ^= 3\n"    // 6
        "x >>= 1\n"   // 3
        "s := 'Just'\n"
        "s ..= 'Script:' .. x\n"
        "s\n";

    JustValue res = eval_ok(&vm, src);
    assert(JUST_IS_STRING(res));
    assert(strcmp(JUST_AS_CSTRING(res), "JustScript:3") == 0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_control_flow_and_match(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "function classify(code) {\n"
        "    return match (code) {\n"
        "        200 => 'OK',\n"
        "        404 => 'Not Found',\n"
        "        500, 502, 503 => 'Server Error',\n"
        "        _ => 'Other'\n"
        "    }\n"
        "}\n"
        "classify(200) .. '|' .. classify(502) .. '|' .. classify(999)\n";

    JustValue res = eval_ok(&vm, src);
    assert(JUST_IS_STRING(res));
    assert(strcmp(JUST_AS_CSTRING(res), "OK|Server Error|Other") == 0);

    // Loops: while, do-while, Luau-style numeric for, break, continue.
    const char* loops =
        "sum := 0\n"
        "for i = 0, 9 {\n"
        "    if (i == 3) { continue }\n"
        "    if (i == 7) { break }\n"
        "    sum += i\n"
        "}\n"
        "// 0+1+2+4+5+6 = 18\n"
        "k := 0\n"
        "do {\n"
        "    k += 1\n"
        "} while (k < 3)\n"
        "sum * 10 + k\n";

    assert(JUST_AS_NUMBER(eval_ok(&vm, loops)) == 183.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_functions_closures_multireturn_and_for_in(void) {
    JustVM vm;
    just_vm_init(&vm);

    // Recursion: Fibonacci
    const char* fib =
        "function fib(n) {\n"
        "    if (n <= 1) { return n }\n"
        "    return fib(n - 1) + fib(n - 2)\n"
        "}\n"
        "fib(10)\n";
    assert(JUST_AS_NUMBER(eval_ok(&vm, fib)) == 55.0);

    // Closures & Upvalues
    const char* closure_src =
        "function make_counter(start) {\n"
        "    n := start\n"
        "    return function() {\n"
        "        n += 1\n"
        "        return n\n"
        "    }\n"
        "}\n"
        "c1 := make_counter(10)\n"
        "c2 := make_counter(100)\n"
        "c1() + c1() + c2()\n"; // 11 + 12 + 101 = 124
    assert(JUST_AS_NUMBER(eval_ok(&vm, closure_src)) == 124.0);

    // Multiple return values & swap
    const char* multi_ret =
        "function divmod(a, b) {\n"
        "    return (a - a % b) / b, a % b\n"
        "}\n"
        "q, r := divmod(17, 5)\n"
        "q, r = r, q\n" // swap: q=2, r=3
        "q * 10 + r\n";
    assert(JUST_AS_NUMBER(eval_ok(&vm, multi_ret)) == 23.0);

    // for ... in with a closure iterator!
    const char* for_in =
        "function range_iter(n) {\n"
        "    i := 0\n"
        "    return function() {\n"
        "        i += 1\n"
        "        if (i > n) { return nil }\n"
        "        return i, i * i\n"
        "    }\n"
        "}\n"
        "total := 0\n"
        "for i, sq in range_iter(4) {\n"
        "    total += sq\n" // 1 + 4 + 9 + 16 = 30
        "}\n"
        "total\n";
    assert(JUST_AS_NUMBER(eval_ok(&vm, for_in)) == 30.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

int main(void) {
    test_modifiers_and_scoping();
    test_compound_assignment();
    test_control_flow_and_match();
    test_functions_closures_multireturn_and_for_in();

    printf("[PASS] All Milestone 3 Modifiers/ControlFlow/Closures tests passed (C23).\n");
    return 0;
}
