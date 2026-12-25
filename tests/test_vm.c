#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "vm.h"

static JustValue eval_ok(JustVM* vm, const char* src) {
    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret(vm, src, &res);
    if (status != JUST_INTERPRET_OK) {
        fprintf(stderr, "Unexpected error on `%s`: %s\n", src, vm->error_message);
        assert(status == JUST_INTERPRET_OK);
    }
    return res;
}

static void test_arithmetic_and_literals(void) {
    JustVM vm;
    just_vm_init(&vm);

    assert(JUST_AS_NUMBER(eval_ok(&vm, "1 + 2 * 3")) == 7.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "(1 + 2) * 3")) == 9.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "17 % 5")) == 2.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "-5 + 3")) == -2.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "0xff")) == 255.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "0b1010_0101")) == 165.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "1_000_000 / 2")) == 500000.0);

    // Comments + optional semicolons + multi-statement returns last expression.
    const char* multi =
        "// line comment\n"
        "10 + 20\n"
        "/* block\n"
        "   comment */\n"
        "40 + 2;\n";
    assert(JUST_AS_NUMBER(eval_ok(&vm, multi)) == 42.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_bitwise_64bit(void) {
    JustVM vm;
    just_vm_init(&vm);

    assert(JUST_AS_NUMBER(eval_ok(&vm, "0b1100 & 0b1010")) == 8.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "0b1100 | 0b1010")) == 14.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "0b1100 ^ 0b1010")) == 6.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "~0")) == -1.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "1 << 3")) == 8.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "64 >> 2")) == 16.0);

    // Verify true 64-bit shift (beyond 32-bit!).
    assert(JUST_AS_NUMBER(eval_ok(&vm, "1 << 40")) == 1099511627776.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "(1 << 40) >> 32")) == 256.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_comparisons_logical_and_ternary(void) {
    JustVM vm;
    just_vm_init(&vm);

    assert(JUST_AS_BOOL(eval_ok(&vm, "3 < 5")));
    assert(JUST_AS_BOOL(eval_ok(&vm, "5 <= 5")));
    assert(!JUST_AS_BOOL(eval_ok(&vm, "5 > 10")));
    assert(JUST_AS_BOOL(eval_ok(&vm, "1 << 3 == 8")));
    assert(JUST_AS_BOOL(eval_ok(&vm, "nil != false")));
    assert(JUST_AS_BOOL(eval_ok(&vm, "!nil")));
    assert(JUST_AS_BOOL(eval_ok(&vm, "!false")));
    assert(!JUST_AS_BOOL(eval_ok(&vm, "!0"))); // Lua-style: 0 is truthy!

    // Short-circuit evaluation: right side would cause runtime error if evaluated!
    JustValue sc1 = eval_ok(&vm, "false && (1 + 'boom')");
    assert(JUST_IS_BOOL(sc1) && !JUST_AS_BOOL(sc1));

    JustValue sc2 = eval_ok(&vm, "true || (1 + 'boom')");
    assert(JUST_IS_BOOL(sc2) && JUST_AS_BOOL(sc2));

    // Lua/JS operand-preserving logical ops.
    JustValue sc3 = eval_ok(&vm, "0 && 'truthy-zero'");
    assert(JUST_IS_STRING(sc3) && strcmp(JUST_AS_CSTRING(sc3), "truthy-zero") == 0);

    JustValue sc4 = eval_ok(&vm, "nil || 'fallback'");
    assert(JUST_IS_STRING(sc4) && strcmp(JUST_AS_CSTRING(sc4), "fallback") == 0);

    // Ternary short-circuit & nesting.
    assert(JUST_AS_NUMBER(eval_ok(&vm, "true ? 10 : (1 + 'boom')")) == 10.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "false ? (1 + 'boom') : 20")) == 20.0);
    assert(JUST_AS_NUMBER(eval_ok(&vm, "false ? 1 : true ? 2 : 3")) == 2.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_string_concat_and_errors(void) {
    JustVM vm;
    just_vm_init(&vm);

    JustValue s = eval_ok(&vm, "'Just' .. \"Script \" .. 2026");
    assert(JUST_IS_STRING(s));
    assert(strcmp(JUST_AS_CSTRING(s), "JustScript 2026") == 0);

    JustValue esc = eval_ok(&vm, "\"a\\nb\\t\\\"c\\\"\"");
    assert(JUST_IS_STRING(esc));
    assert(strcmp(JUST_AS_CSTRING(esc), "a\nb\t\"c\"") == 0);

    // Compile error & runtime error handling.
    JustValue dummy = JUST_NIL();
    assert(just_vm_interpret(&vm, "1 + * 2", &dummy) == JUST_INTERPRET_COMPILE_ERROR);
    assert(just_vm_interpret(&vm, "1 + 'bad'", &dummy) == JUST_INTERPRET_RUNTIME_ERROR);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

int main(void) {
    test_arithmetic_and_literals();
    test_bitwise_64bit();
    test_comparisons_logical_and_ternary();
    test_string_concat_and_errors();

    printf("[PASS] All Milestone 2 Lexer/AST/Compiler/VM tests passed (C23).\n");
    return 0;
}
