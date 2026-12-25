#ifndef JUST_OBJECT_H
#define JUST_OBJECT_H

#include "chunk.h"
#include "common.h"
#include "memory.h"
#include "table.h"
#include "value.h"

typedef struct JustVM JustVM;

typedef enum : uint8_t {
    JUST_OBJ_STRING = 0,
    JUST_OBJ_TABLE,
    JUST_OBJ_FUNCTION,
    JUST_OBJ_CLOSURE,
    JUST_OBJ_UPVALUE,
    JUST_OBJ_NATIVE,
    JUST_OBJ_THREAD,
} JustObjType;

struct JustObj {
    JustObjType type;
    bool is_marked;
    struct JustObj* next;
};

struct JustObjString {
    JustObj obj;
    size_t length;
    uint32_t hash;
    char chars[]; // Flexible array member (null-terminated)
};

typedef struct JustObjTable {
    JustObj obj;
    JustTableMap entries;
    struct JustObjTable* metatable;
    bool is_readonly;
    bool gc_finalized;
} JustObjTable;

typedef struct JustObjFunction {
    JustObj obj;
    uint8_t arity;
    uint16_t upvalue_count;
    JustChunk chunk;
    JustObjString* name;
} JustObjFunction;

typedef struct JustObjUpvalue {
    JustObj obj;
    JustValue* location;
    JustValue closed;
    struct JustObjUpvalue* next;
} JustObjUpvalue;

typedef struct JustObjClosure {
    JustObj obj;
    JustObjFunction* function;
    JustObjUpvalue** upvalues;
    uint16_t upvalue_count;
    JustObjTable* module_env;
    JustObjTable* module_exports;
    JustObjString* module_dir;
} JustObjClosure;

// Native function pushes 0..N return values via just_vm_push and returns the count,
// or returns -1 if it raised a runtime error.
typedef int (*JustNativeFn)(JustVM* vm, int arg_count, JustValue* args);

typedef struct JustObjNative {
    JustObj obj;
    JustNativeFn function;
    JustObjString* name;
} JustObjNative;

#define JUST_OBJ_TYPE(v)    (JUST_AS_OBJ(v)->type)
#define JUST_IS_STRING(v)   (JUST_IS_OBJ(v) && JUST_OBJ_TYPE(v) == JUST_OBJ_STRING)
#define JUST_IS_TABLE(v)    (JUST_IS_OBJ(v) && JUST_OBJ_TYPE(v) == JUST_OBJ_TABLE)
#define JUST_IS_FUNCTION(v) (JUST_IS_OBJ(v) && JUST_OBJ_TYPE(v) == JUST_OBJ_FUNCTION)
#define JUST_IS_CLOSURE(v)  (JUST_IS_OBJ(v) && JUST_OBJ_TYPE(v) == JUST_OBJ_CLOSURE)
#define JUST_IS_NATIVE(v)   (JUST_IS_OBJ(v) && JUST_OBJ_TYPE(v) == JUST_OBJ_NATIVE)

#define JUST_AS_STRING(v)   ((JustObjString*)JUST_AS_OBJ(v))
#define JUST_AS_CSTRING(v)  (JUST_AS_STRING(v)->chars)
#define JUST_AS_TABLE(v)    ((JustObjTable*)JUST_AS_OBJ(v))
#define JUST_AS_FUNCTION(v) ((JustObjFunction*)JUST_AS_OBJ(v))
#define JUST_AS_CLOSURE(v)  ((JustObjClosure*)JUST_AS_OBJ(v))
#define JUST_AS_NATIVE(v)   ((JustObjNative*)JUST_AS_OBJ(v))

// String creation (interned via heap->strings)
[[nodiscard]] JustObjString* just_string_copy(JustHeap* heap, const char* chars, size_t length);
[[nodiscard]] JustObjString* just_string_from_cstr(JustHeap* heap, const char* cstr);

// Table creation & raw operations
[[nodiscard]] JustObjTable* just_table_new(JustHeap* heap);
[[nodiscard]] bool just_table_rawget(const JustObjTable* table, JustValue key, JustValue* out_value);
[[nodiscard]] bool just_table_rawset(JustHeap* heap, JustObjTable* table, JustValue key, JustValue value);
void just_table_set_metatable(JustObjTable* table, JustObjTable* metatable);
[[nodiscard]] JustObjTable* just_table_get_metatable(const JustObjTable* table);
void just_table_make_readonly(JustObjTable* table);

// Function, Closure, Upvalue, Native creation
[[nodiscard]] JustObjFunction* just_function_new(JustHeap* heap);
[[nodiscard]] JustObjClosure* just_closure_new(JustHeap* heap, JustObjFunction* function);
[[nodiscard]] JustObjUpvalue* just_upvalue_new(JustHeap* heap, JustValue* slot);
[[nodiscard]] JustObjNative* just_native_new(JustHeap* heap, JustNativeFn function, JustObjString* name);

// Introspection: type(v) vs typeof(v) (__type)
[[nodiscard]] const char* just_value_type_name(JustValue value);
[[nodiscard]] const char* just_value_typeof_name(JustHeap* heap, JustValue value);

void just_obj_print(JustValue value);
void just_obj_free(JustHeap* heap, JustObj* obj);

#endif // JUST_OBJECT_H
