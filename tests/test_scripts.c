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
    expect_error("unterminated string", "x = \"hello", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("unterminated block comment", "/* never closed", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("invalid hex literal", "x = 0x", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("invalid binary literal", "x = 0b2", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("missing closing brace", "if (true) { x = 1", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("invalid assignment target", "(1 + 2) = 3", JUST_INTERPRET_COMPILE_ERROR);

    // Compiler / Modifier errors
    expect_error("break outside loop", "break", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("continue outside loop", "continue", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("const upvalue reassign",
                 "function outer() { const a = 1; return function() { a = 2 } }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("const local redeclare",
                 "function f() { local const x = 1; local x = 2 }",
                 JUST_INTERPRET_COMPILE_ERROR);
    expect_error("public inside nested block", "{ public x = 1 }", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("public local combo", "public local x = 1", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("readonly function", "readonly function f() {}", JUST_INTERPRET_COMPILE_ERROR);
    expect_error("duplicate modifier", "const const x = 1", JUST_INTERPRET_COMPILE_ERROR);

    // Runtime errors
    expect_error("undefined variable", "x = does_not_exist", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("call number", "x = 123\nx()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("call table without __call", "t = {}\nt()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("index nil", "x = nil\ny = x.a", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("write readonly table", "readonly t = { a: 1 }\nt.a = 2", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("rawset readonly table", "readonly t = { a: 1 }\nrawset(t, 'a', 2)", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("stack overflow recursion", "function f() { return f() }\nf()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("infinite __index cycle", "a = {}\nsetmetatable(a, { __index: a })\nx = a.z", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("infinite __newindex cycle", "a = {}\nsetmetatable(a, { __newindex: a })\na.z = 1", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("infinite __call cycle", "a = {}\nsetmetatable(a, { __call: a })\na()", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("assert failure", "assert(false, 'boom')", JUST_INTERPRET_RUNTIME_ERROR);
    expect_error("len on number", "x = #42", JUST_INTERPRET_RUNTIME_ERROR);

    printf("  [ok] 26 negative/error edge cases\n");
}

int main(void) {
    printf("Running JustScript (.jus) end-to-end test suite:\n");
    run_script_expect_ok("tests/scripts/01_arithmetic_bitwise.jus", "ok-01");
    run_script_expect_ok("tests/scripts/02_scoping_closures.jus", "ok-02");
    run_script_expect_ok("tests/scripts/03_control_flow_match.jus", "ok-03");
    run_script_expect_ok("tests/scripts/04_tables_metatables.jus", "ok-04");
    run_script_expect_ok("tests/scripts/05_algorithms.jus", "ok-05");
    run_negative_tests();

    printf("[PASS] All JustScript (.jus) end-to-end & adversarial tests passed!\n");
    return 0;
}
