#include "value.h"

#include <stdio.h>
#include <string.h>

#include "memory.h"
#include "object.h"

void just_value_array_init(JustValueArray* array) {
    array->values = nullptr;
    array->capacity = 0;
    array->count = 0;
}

void just_value_array_write(JustHeap* heap, JustValueArray* array, JustValue value) {
    if (array->capacity < array->count + 1) {
        size_t old_capacity = array->capacity;
        array->capacity = JUST_GROW_CAPACITY(old_capacity);
        array->values = JUST_GROW_ARRAY(heap, JustValue, array->values, old_capacity, array->capacity);
    }
    array->values[array->count++] = value;
}

void just_value_array_free(JustHeap* heap, JustValueArray* array) {
    JUST_FREE_ARRAY(heap, JustValue, array->values, array->capacity);
    just_value_array_init(array);
}

static uint32_t hash_u64(uint64_t x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return (uint32_t)x;
}

uint32_t just_value_hash(JustValue value) {
    if (JUST_IS_OBJ(value)) {
        JustObj* obj = JUST_AS_OBJ(value);
        if (obj->type == JUST_OBJ_STRING) {
            return ((JustObjString*)obj)->hash;
        }
        return hash_u64((uint64_t)(uintptr_t)obj);
    }
    if (JUST_IS_NUMBER(value)) {
        double num = JUST_AS_NUMBER(value);
        // Normalize -0.0 to +0.0 so equal numbers always share a hash.
        if (num == 0.0) {
            num = 0.0;
        }
        uint64_t bits = 0;
        memcpy(&bits, &num, sizeof(bits));
        return hash_u64(bits);
    }
    if (JUST_IS_BOOL(value)) {
        return JUST_AS_BOOL(value) ? 1u : 2u;
    }
    return 0;
}

void just_value_print(JustValue value) {
    if (JUST_IS_NIL(value)) {
        printf("nil");
    } else if (JUST_IS_BOOL(value)) {
        printf(JUST_AS_BOOL(value) ? "true" : "false");
    } else if (JUST_IS_NUMBER(value)) {
        printf("%.14g", JUST_AS_NUMBER(value));
    } else if (JUST_IS_OBJ(value)) {
        just_obj_print(value);
    }
}
