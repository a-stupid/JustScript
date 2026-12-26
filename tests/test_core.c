#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "memory.h"
#include "object.h"
#include "table.h"
#include "value.h"

static void test_values_and_truthiness(void) {
    JustHeap heap;
    just_heap_init(&heap);

    // Lua-style truthiness: only nil and false are falsy.
    assert(just_value_is_falsy(JUST_NIL()));
    assert(just_value_is_falsy(JUST_BOOL(false)));
    assert(!just_value_is_falsy(JUST_BOOL(true)));
    assert(!just_value_is_falsy(JUST_NUMBER(0.0)));
    assert(!just_value_is_falsy(JUST_NUMBER(-1.0)));

    JustObjString* empty = just_string_from_cstr(&heap, "");
    JustObjTable* tbl = just_table_new(&heap);
    assert(!just_value_is_falsy(JUST_OBJ(empty)));
    assert(!just_value_is_falsy(JUST_OBJ(tbl)));

    // Equality & -0.0 == +0.0 hashing consistency.
    assert(just_values_equal(JUST_NIL(), JUST_NIL()));
    assert(just_values_equal(JUST_NUMBER(-0.0), JUST_NUMBER(0.0)));
    assert(just_value_hash(JUST_NUMBER(-0.0)) == just_value_hash(JUST_NUMBER(0.0)));
    assert(!just_values_equal(JUST_NUMBER(1.0), JUST_BOOL(true)));

    just_heap_free(&heap);
    assert(heap.bytes_allocated == 0);
}

static void test_string_interning(void) {
    JustHeap heap;
    just_heap_init(&heap);

    JustObjString* a = just_string_from_cstr(&heap, "JustScript");
    JustObjString* b = just_string_copy(&heap, "JustScript!", 10);
    JustObjString* c = just_string_from_cstr(&heap, "Different");

    // Interned strings share the exact same pointer.
    assert(a == b);
    assert(a != c);
    assert(just_values_equal(JUST_OBJ(a), JUST_OBJ(b)));
    assert(!just_values_equal(JUST_OBJ(a), JUST_OBJ(c)));
    assert(heap.strings.live_count == 2);

    just_heap_free(&heap);
    assert(heap.bytes_allocated == 0);
}

static void test_table_mixed_keys_and_resize(void) {
    JustHeap heap;
    just_heap_init(&heap);

    JustObjTable* tbl = just_table_new(&heap);
    JustObjString* k_name = just_string_from_cstr(&heap, "name");
    JustObjString* v_name = just_string_from_cstr(&heap, "JustScript");
    JustObjTable* k_obj = just_table_new(&heap);

    assert(just_table_rawset(&heap, tbl, JUST_OBJ(k_name), JUST_OBJ(v_name)));
    assert(just_table_rawset(&heap, tbl, JUST_NUMBER(0), JUST_NUMBER(100)));
    assert(just_table_rawset(&heap, tbl, JUST_BOOL(true), JUST_NUMBER(42)));
    assert(just_table_rawset(&heap, tbl, JUST_OBJ(k_obj), JUST_BOOL(false)));

    JustValue out = JUST_NIL();
    assert(just_table_rawget(tbl, JUST_OBJ(k_name), &out) && JUST_AS_STRING(out) == v_name);
    assert(just_table_rawget(tbl, JUST_NUMBER(0), &out) && JUST_AS_NUMBER(out) == 100.0);
    assert(just_table_rawget(tbl, JUST_BOOL(true), &out) && JUST_AS_NUMBER(out) == 42.0);
    assert(just_table_rawget(tbl, JUST_OBJ(k_obj), &out) && JUST_IS_BOOL(out) && !JUST_AS_BOOL(out));

    // Setting nil deletes the key.
    assert(just_table_rawset(&heap, tbl, JUST_NUMBER(0), JUST_NIL()));
    assert(!just_table_rawget(tbl, JUST_NUMBER(0), &out));

    // NaN and nil keys are rejected cleanly.
    assert(!just_table_map_set(&heap, &tbl->entries, JUST_NIL(), JUST_NUMBER(1)));
    assert(!just_table_map_set(&heap, &tbl->entries, JUST_NUMBER(NAN), JUST_NUMBER(1)));

    // Stress resize with 1,000 numeric keys + deletes.
    for (int i = 0; i < 1000; i++) {
        assert(just_table_rawset(&heap, tbl, JUST_NUMBER((double)i), JUST_NUMBER((double)(i * 2))));
    }
    for (int i = 0; i < 500; i++) {
        assert(just_table_rawset(&heap, tbl, JUST_NUMBER((double)i), JUST_NIL()));
    }
    for (int i = 0; i < 1000; i++) {
        bool found = just_table_rawget(tbl, JUST_NUMBER((double)i), &out);
        if (i < 500) {
            assert(!found);
        } else {
            assert(found && JUST_AS_NUMBER(out) == (double)(i * 2));
        }
    }

    just_heap_free(&heap);
    assert(heap.bytes_allocated == 0);
}

static void test_metatable_readonly_and_typeof(void) {
    JustHeap heap;
    just_heap_init(&heap);

    JustObjTable* vec_mt = just_table_new(&heap);
    JustObjString* k_type = just_string_from_cstr(&heap, "__type");
    JustObjString* v_vec2 = just_string_from_cstr(&heap, "Vec2");
    assert(just_table_rawset(&heap, vec_mt, JUST_OBJ(k_type), JUST_OBJ(v_vec2)));

    JustObjTable* v = just_table_new(&heap);
    JustObjString* k_x = just_string_from_cstr(&heap, "x");
    assert(just_table_rawset(&heap, v, JUST_OBJ(k_x), JUST_NUMBER(3)));

    // Before attaching metatable: both type() and typeof() return "table".
    assert(strcmp(just_value_type_name(JUST_OBJ(v)), "table") == 0);
    assert(strcmp(just_value_typeof_name(&heap, JUST_OBJ(v)), "table") == 0);

    // After attaching metatable with __type = "Vec2":
    // type(v) stays "table", typeof(v) becomes "Vec2".
    just_table_set_metatable(v, vec_mt);
    assert(just_table_get_metatable(v) == vec_mt);
    assert(strcmp(just_value_type_name(JUST_OBJ(v)), "table") == 0);
    assert(strcmp(just_value_typeof_name(&heap, JUST_OBJ(v)), "Vec2") == 0);

    // Readonly enforcement.
    just_table_make_readonly(v);
    assert(!just_table_rawset(&heap, v, JUST_OBJ(k_x), JUST_NUMBER(99)));
    JustValue out = JUST_NIL();
    assert(just_table_rawget(v, JUST_OBJ(k_x), &out) && JUST_AS_NUMBER(out) == 3.0);

    just_heap_free(&heap);
    assert(heap.bytes_allocated == 0);
}

int main(void) {
    test_values_and_truthiness();
    test_string_interning();
    test_table_mixed_keys_and_resize();
    test_metatable_readonly_and_typeof();

    printf("[PASS] All Milestone 1 core runtime tests passed (C23).\n");
    return 0;
}
