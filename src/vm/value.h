#ifndef JUST_VALUE_H
#define JUST_VALUE_H

#include "common.h"

typedef struct JustObj JustObj;
typedef struct JustHeap JustHeap;

typedef enum : uint8_t {
    JUST_VAL_NIL = 0,
    JUST_VAL_BOOL,
    JUST_VAL_NUMBER,
    JUST_VAL_OBJ,
} JustValueType;

typedef struct {
    JustValueType type;
    union {
        bool boolean;
        double number;
        JustObj* obj;
    } as;
} JustValue;

#define JUST_NIL()        ((JustValue){ .type = JUST_VAL_NIL, .as = { .number = 0.0 } })
#define JUST_BOOL(val)    ((JustValue){ .type = JUST_VAL_BOOL, .as = { .boolean = (val) } })
#define JUST_NUMBER(val)  ((JustValue){ .type = JUST_VAL_NUMBER, .as = { .number = (val) } })
#define JUST_OBJ(object)  ((JustValue){ .type = JUST_VAL_OBJ, .as = { .obj = (JustObj*)(object) } })

#define JUST_IS_NIL(v)    ((v).type == JUST_VAL_NIL)
#define JUST_IS_BOOL(v)   ((v).type == JUST_VAL_BOOL)
#define JUST_IS_NUMBER(v) ((v).type == JUST_VAL_NUMBER)
#define JUST_IS_OBJ(v)    ((v).type == JUST_VAL_OBJ)

#define JUST_AS_BOOL(v)   ((v).as.boolean)
#define JUST_AS_NUMBER(v) ((v).as.number)
#define JUST_AS_OBJ(v)    ((v).as.obj)

typedef struct {
    size_t capacity;
    size_t count;
    JustValue* values;
} JustValueArray;

void just_value_array_init(JustValueArray* array);
void just_value_array_write(JustHeap* heap, JustValueArray* array, JustValue value);
void just_value_array_free(JustHeap* heap, JustValueArray* array);

// Lua-style truthiness: only `nil` and `false` are falsy.
[[nodiscard]] bool just_value_is_falsy(JustValue value);
[[nodiscard]] bool just_values_equal(JustValue a, JustValue b);
[[nodiscard]] uint32_t just_value_hash(JustValue value);
void just_value_print(JustValue value);

#endif // JUST_VALUE_H
