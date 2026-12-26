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

static void expect_runtime_error(const char* src) {
    JustVM vm;
    just_vm_init(&vm);
    JustValue res = JUST_NIL();
    JustInterpretResult status = just_vm_interpret(&vm, src, &res);
    if (status != JUST_INTERPRET_RUNTIME_ERROR) {
        fprintf(stderr, "Expected runtime error on:\n%s\nGot status=%d\n", src, (int)status);
        assert(status == JUST_INTERPRET_RUNTIME_ERROR);
    }
    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

static void test_tables_arrays_and_readonly(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "key := 'dynamic'\n"
        "obj := { x: 10, [key]: 20 }\n"
        "obj.x += 5\n"
        "obj['dynamic'] *= 2\n"
        "arr := [10, 20, 30]\n"
        "arr[1] += 5\n"
        "obj.x + obj.dynamic + arr[1] + #arr + #'abc'\n"; // 15 + 40 + 25 + 3 + 3 = 86

    assert(JUST_AS_NUMBER(eval_ok(&vm, src)) == 86.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);

    // Readonly enforcement via OP_SET_TABLE and rawset.
    expect_runtime_error("readonly cfg = { port: 8080 }\ncfg.port = 9000\n");
    expect_runtime_error("readonly cfg = { port: 8080 }\nrawset(cfg, 'port', 9000)\n");
}

static void test_vec2_metatable_and_typeof(void) {
    JustVM vm;
    just_vm_init(&vm);

    // Exact Vector2 pattern from docs/03-Tables-and-Metatables.md!
    const char* src =
        "vec_mt := {}\n"
        "vec_mt.__type = 'Vec2'\n"
        "vec_mt.__add = function(a, b) {\n"
        "    return setmetatable({ x: a.x + b.x, y: a.y + b.y }, vec_mt)\n"
        "}\n"
        "vec_mt.__unm = function(a) {\n"
        "    return setmetatable({ x: -a.x, y: -a.y }, vec_mt)\n"
        "}\n"
        "vec_mt.__eq = function(a, b) {\n"
        "    return a.x == b.x && a.y == b.y\n"
        "}\n"
        "vec_mt.__tostring = function(self) {\n"
        "    return '(' .. self.x .. ', ' .. self.y .. ')'\n"
        "}\n"
        "vec_mt.__index = function(self, key) {\n"
        "    return vec_mt[key]\n"
        "}\n"
        "vec_mt.length_sq = function(self) {\n"
        "    return self.x * self.x + self.y * self.y\n"
        "}\n"
        "public const function Vec(x, y) {\n"
        "    v := { x: x, y: y }\n"
        "    return setmetatable(v, vec_mt)\n"
        "}\n"
        "a := Vec(3, 4)\n"
        "b := Vec(1, 2)\n"
        "c := a + b\n"
        "neg := -b\n"
        "same := (c == Vec(4, 6))\n"
        "raw_eq := rawequal(c, Vec(4, 6))\n"
        "tostring(c) .. '|' .. a.length_sq(a) .. '|' .. type(a) .. '|' .. typeof(a) .. '|' .. same .. '|' .. raw_eq .. '|' .. tostring(neg)\n";

    JustValue res = eval_ok(&vm, src);
    assert(JUST_IS_STRING(res));
    assert(strcmp(JUST_AS_CSTRING(res), "(4, 6)|25|table|Vec2|true|false|(-1, -2)") == 0);

    // Dynamic __type function + table-chain __index + __call + __newindex + bitwise __bor.
    const char* more =
        "base := { tag: 'base-val' }\n"
        "child := setmetatable({}, { __index: base })\n"
        "counter_mt := {\n"
        "    __type: function(self) { return 'Counter<' .. self.n .. '>' },\n"
        "    __call: function(self, step) {\n"
        "        self.n += step\n"
        "        return self.n\n"
        "    },\n"
        "    __len: function(self) { return self.n },\n"
        "    __bor: function(a, b) { return a.n | b.n }\n"
        "}\n"
        "c1 := setmetatable({ n: 4 }, counter_mt)\n"
        "c2 := setmetatable({ n: 2 }, counter_mt)\n"
        "c1(4)\n" // n becomes 8
        "child.tag .. '|' .. typeof(c1) .. '|' .. #c1 .. '|' .. (c1 | c2)\n";

    JustValue res2 = eval_ok(&vm, more);
    assert(JUST_IS_STRING(res2));
    assert(strcmp(JUST_AS_CSTRING(res2), "base-val|Counter<8>|8|10") == 0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);

    // Infinite __index cycle triggers depth guard cleanly.
    expect_runtime_error("a := {}\nsetmetatable(a, { __index: a })\nx := a.missing\n");
}

static void test_pairs_and_ipairs(void) {
    JustVM vm;
    just_vm_init(&vm);

    const char* src =
        "nums := [10, 20, 30, 40]\n"
        "isum := 0\n"
        "for (i, v in ipairs(nums)) {\n"
        "    isum += i + v\n" // (0+10)+(1+20)+(2+30)+(3+40) = 106
        "}\n"
        "map := { a: 1, b: 2, c: 3 }\n"
        "psum := 0\n"
        "for (k, v in pairs(map)) {\n"
        "    psum += v\n" // 6
        "}\n"
        "isum * 10 + psum\n";

    assert(JUST_AS_NUMBER(eval_ok(&vm, src)) == 1066.0);

    just_vm_free(&vm);
    assert(vm.heap.bytes_allocated == 0);
}

int main(void) {
    test_tables_arrays_and_readonly();
    test_vec2_metatable_and_typeof();
    test_pairs_and_ipairs();

    printf("[PASS] All Milestone 4 Tables/Metatables/Introspection tests passed (C23).\n");
    return 0;
}
