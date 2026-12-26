#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vm.h"

static char* read_file_all(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f == nullptr) {
        fprintf(stderr, "Failed to open test script: %s\n", path);
        exit(EXIT_FAILURE);
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);

    char* buf = (char*)malloc((size_t)size + 1);
    assert(buf != nullptr);
    size_t read_n = fread(buf, 1, (size_t)size, f);
    buf[read_n] = '\0';
    fclose(f);
    return buf;
}

static void run_script_expect_ok(const char* path, const char* expected_str) {
    char* src = read_file_all(path);

    JustVM vm;
    just_vm_init(&vm);

    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret(&vm, src, &res);
    if (status != JUST_INTERPRET_OK) {
        fprintf(stderr, "[FAIL] %s -> %s\n", path, vm.error_message);
        free(src);
        just_vm_free(&vm);
        exit(EXIT_FAILURE);
    }

    if (!JUST_IS_STRING(res) || strcmp(JUST_AS_CSTRING(res), expected_str) != 0) {
        fprintf(stderr, "[FAIL] %s: expected return \"%s\", got ", path, expected_str);
        just_value_print(res);
        fprintf(stderr, "\n");
        free(src);
        just_vm_free(&vm);
        exit(EXIT_FAILURE);
    }

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
    free(src);
    printf("  [ok] %s\n", path);
}

static void expect_error(const char* label, const char* src, JustInterpretResult expected) {
    JustVM vm;
    just_vm_init(&vm);

    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret(&vm, src, &res);
    if (status != expected) {
        fprintf(stderr, "[FAIL] negative test '%s': expected status %d, got %d (msg: %s)\n",
                label, (int)expected, (int)status, vm.error_message);
        just_vm_free(&vm);
        exit(EXIT_FAILURE);
    }

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void run_negative_tests(void) {
    // Lexer / Parser errors
    expect_error("unterminated string", "x := \"hello", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("unterminated block comment", "/* never closed", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("invalid hex literal", "x := 0x", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("invalid binary literal", "x := 0b2", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("missing closing brace", "if (true) { x := 1", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("invalid assignment target", "(1 + 2) = 3", JUST_INTERPRET_COMPILE_ERROR);

    // Compiler / Modifier errors
    expect_error("break outside loop", "break", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("continue outside loop", "continue", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("const upvalue reassign",
                 "function outer() { const a = 1; return function() { a = 2 } }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("duplicate := in same scope",
                 "function f() { x := 1; x := 2 }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("const redeclare in same scope",
                 "function f() { const x = 1; x := 2 }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("public inside nested block", "{ public x = 1 }", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("readonly function", "readonly function f() {}", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("duplicate modifier", "const const x = 1", JUST_INTERPRET_COMPILE_ERROR);

    // Runtime errors
    expect_error("assign undeclared variable", "never_declared = 1", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("undefined variable", "x := does_not_exist", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("call number", "x := 123\nx()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("call table without __call", "t := {}\nt()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("index nil", "x := nil\ny := x.a", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("write readonly table", "readonly t = { a: 1 }\nt.a = 2", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("rawset readonly table", "readonly t = { a: 1 }\nrawset(t, 'a', 2)", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("stack overflow recursion", "function f() { return f() }\nf()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("infinite __index cycle", "a := {}\nsetmetatable(a, { __index: a })\nx := a.z", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("infinite __newindex cycle", "a := {}\nsetmetatable(a, { __newindex: a })\na.z = 1", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("infinite __call cycle", "a := {}\nsetmetatable(a, { __call: a })\na()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("assert failure", "assert(false, 'boom')", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("len on number", "x := #42", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("positional after named arg",
                 "function f(a, b) { return a }\nf(a = 1, 2)",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("duplicate named arg",
                 "function f(a, b) { return a }\nf(a = 1, a = 2)",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("colon rejected in default param",
                 "function f(a: 1) { return a }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("duplicate parameter name",
                 "function f(a, a) { return a }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("modifier on method decl",
                 "T := {}\npublic function T:m() {}",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("unknown named arg",
                 "function f(a = 1) { return a }\nf(nope = 2)",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("param passed positional and named",
                 "function f(a = 1, b = 2) { return a + b }\nf(10, a = 20)",
                 JUST_INTERPRET_RUNTIME_ERROR);

    // Milestone 9 negative/adversarial tests
    expect_error("enum const reassign",
                 "enum E { A, B }\nE = 1",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("enum readonly mutate",
                 "enum E { A, B }\nE.A = 99",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("enum duplicate member",
                 "enum E { A, A }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("public enum inside block",
                 "{ public enum E { A } }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("overload with default param (new has default)",
                 "function f(a) { return a }\nfunction f(a, b = 1) { return a + b }",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("overload with default param (existing has default)",
                 "function f(a, b = 1) { return a + b }\nfunction f(a) { return a }",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("overload no matching arity",
                 "function f(a) { return a }\nfunction f(a, b, c) { return a + b + c }\nf(1, 2)",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("overload named args rejected",
                 "function f(a) { return a }\nfunction f(a, b) { return a + b }\nf(a = 1)",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("const function cannot be overloaded",
                 "const function f(a) { return a }\nfunction f(a, b) { return a + b }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("rest param not last",
                 "function f(...a, b) { return b }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("rest param with default",
                 "function f(...a = 1) { return a }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("spread non-table in array",
                 "x := [...42]",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("spread non-table in call",
                 "function f(a) { return a }\nf(...42)",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("assign through optional chaining",
                 "a := {}\na?.b = 1",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("non-optional step after non-nil optional",
                 "u := { address: nil }\nx := u?.address.city",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("tonumber invalid base",
                 "x := tonumber('10', 1)",
                 JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("unterminated template string",
                 "x := `hello ${1 + 2",
                 JUST_INTERPRET_COMPILE_ERROR);

    printf("  [ok] 51 negative/error edge cases\n");
}

int main(void) {
    printf("Running JustScript (.jus) end-to-end test suite:\n");
    run_script_expect_ok("tests/scripts/01_arithmetic_bitwise.jus", "ok-01");
    run_script_expect_ok("tests/scripts/02_scoping_closures.jus", "ok-02");
    run_script_expect_ok("tests/scripts/03_control_flow_match.jus", "ok-03");
    run_script_expect_ok("tests/scripts/04_tables_metatables.jus", "ok-04");
    run_script_expect_ok("tests/scripts/05_algorithms.jus", "ok-05");
    run_script_expect_ok("tests/scripts/06_methods_and_named_args.jus", "ok-06");
    run_script_expect_ok("tests/scripts/07_modern_syntax.jus", "ok-07");
    run_script_expect_ok("tests/scripts/08_stdlib_and_primitives.jus", "ok-08");
    run_script_expect_ok("tests/scripts/09_debug_metatables_weak.jus", "ok-09");
    run_negative_tests();

    printf("[PASS] All JustScript (.jus) end-to-end & adversarial tests passed!\n");
    return 0;
}
