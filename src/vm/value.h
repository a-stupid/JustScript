#ifndef JUST_VALUE_H
#define JUST_VALUE_H

#include <string.h>

#include "common.h"

typedef struct JustObj JustObj;
typedef struct JustHeap JustHeap;

#ifndef JUST_VALUE_DEFINED
#define JUST_VALUE_DEFINED
// 64-bit NaN-boxed value representation (8 bytes).
typedef uint64_t JustValue;
#endif

// IEEE-754 quiet NaN boxing layout:
// - Numbers: any uint64_t where (v & JUST_QNAN) != JUST_QNAN
//   (canonical NaN is stored as 0x7ff8000000000000ULL so bit 50 is always 0)
// - nil:   JUST_QNAN | 1
// - false: JUST_QNAN | 2
// - true:  JUST_QNAN | 3
// - Obj*:  JUST_SIGN_BIT | JUST_QNAN | (48-bit pointer)
#define JUST_SIGN_BIT      ((uint64_t)0x8000000000000000ULL)
#define JUST_QNAN          ((uint64_t)0x7ffc000000000000ULL)
#define JUST_CANONICAL_NAN ((uint64_t)0x7ff8000000000000ULL)

#define JUST_TAG_NIL       1ULL
#define JUST_TAG_FALSE     2ULL
#define JUST_TAG_TRUE      3ULL

#define JUST_NIL_VAL       ((JustValue)(JUST_QNAN | JUST_TAG_NIL))
#define JUST_FALSE_VAL     ((JustValue)(JUST_QNAN | JUST_TAG_FALSE))
#define JUST_TRUE_VAL      ((JustValue)(JUST_QNAN | JUST_TAG_TRUE))

static inline JustValue just_num_to_val(double num) {
    uint64_t bits = 0;
    memcpy(&bits, &num, sizeof(bits));
    if ((bits & JUST_QNAN) == JUST_QNAN) {
        return JUST_CANONICAL_NAN;
    }
    return bits;
}

static inline double just_val_to_num(JustValue val) {
    double num = 0.0;
    memcpy(&num, &val, sizeof(num));
    return num;
}

#define JUST_NIL()         (JUST_NIL_VAL)
#define JUST_BOOL(val)     ((val) ? JUST_TRUE_VAL : JUST_FALSE_VAL)
#define JUST_NUMBER(val)   just_num_to_val((double)(val))
#define JUST_OBJ(object)   ((JustValue)(JUST_SIGN_BIT | JUST_QNAN | (uint64_t)(uintptr_t)(object)))

#define JUST_IS_NIL(v)     ((v) == JUST_NIL_VAL)
#define JUST_IS_BOOL(v)    (((v) | 1ULL) == JUST_TRUE_VAL)
#define JUST_IS_NUMBER(v)  (((v) & JUST_QNAN) != JUST_QNAN)
#define JUST_IS_OBJ(v)     (((v) & (JUST_SIGN_BIT | JUST_QNAN)) == (JUST_SIGN_BIT | JUST_QNAN))

#define JUST_AS_BOOL(v)    ((v) == JUST_TRUE_VAL)
#define JUST_AS_NUMBER(v)  just_val_to_num(v)
#define JUST_AS_OBJ(v)     ((JustObj*)(uintptr_t)((v) & ~(JUST_SIGN_BIT | JUST_QNAN)))

typedef struct {
    size_t capacity;
    size_t count;
    JustValue* values;
} JustValueArray;

void just_value_array_init(JustValueArray* array);
void just_value_array_write(JustHeap* heap, JustValueArray* array, JustValue value);
void just_value_array_free(JustHeap* heap, JustValueArray* array);

// Lua-style truthiness: only `nil` and `false` are falsy.
static inline bool just_value_is_falsy(JustValue value) {
    return value == JUST_NIL_VAL || value == JUST_FALSE_VAL;
}

static inline bool just_values_equal(JustValue a, JustValue b) {
    if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
        return JUST_AS_NUMBER(a) == JUST_AS_NUMBER(b);
    }
    return a == b;
}

[[nodiscard]] uint32_t just_value_hash(JustValue value);
void just_value_print(JustValue value);

#endif // JUST_VALUE_H
