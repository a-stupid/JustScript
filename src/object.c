#include "object.h"

#include <stdio.h>
#include <string.h>

#include "vm.h"

static uint32_t hash_string_fnv1a(const char* key, size_t length) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++) {
        hash ^= (uint8_t)key[i];
        hash *= 16777619u;
    }
    return hash;
}

static JustObj* allocate_object(JustHeap* heap, size_t size, JustObjType type) {
    JustObj* obj = (JustObj*)just_reallocate(heap, nullptr, 0, size);
    obj->type = type;
    obj->is_marked = false;
    obj->next = heap->objects;
    heap->objects = obj;
    return obj;
}

JustObjString* just_string_copy(JustHeap* heap, const char* chars, size_t length) {
    uint32_t hash = hash_string_fnv1a(chars, length);
    JustObjString* interned = just_table_map_find_string(&heap->strings, chars, length, hash);
    if (interned != nullptr) {
        return interned;
    }

    size_t alloc_size = sizeof(JustObjString) + length + 1;
    JustObjString* str = (JustObjString*)allocate_object(heap, alloc_size, JUST_OBJ_STRING);
    str->length = length;
    str->hash = hash;
    if (length > 0) {
        memcpy(str->chars, chars, length);
    }
    str->chars[length] = '\0';

    // Suppress GC while inserting the brand-new string into the interning table.
    heap->gc_suppress_depth++;
    just_table_map_set(heap, &heap->strings, JUST_OBJ(str), JUST_BOOL(true));
    heap->gc_suppress_depth--;
    return str;
}

JustObjString* just_string_from_cstr(JustHeap* heap, const char* cstr) {
    return just_string_copy(heap, cstr, strlen(cstr));
}

JustObjTable* just_table_new(JustHeap* heap) {
    JustObjTable* table = (JustObjTable*)allocate_object(heap, sizeof(JustObjTable), JUST_OBJ_TABLE);
    just_table_map_init(&table->entries);
    table->metatable = nullptr;
    table->is_readonly = false;
    table->gc_finalized = false;
    return table;
}

bool just_table_rawget(const JustObjTable* table, JustValue key, JustValue* out_value) {
    return just_table_map_get(&table->entries, key, out_value);
}

bool just_table_rawset(JustHeap* heap, JustObjTable* table, JustValue key, JustValue value) {
    if (table->is_readonly) {
        return false;
    }
    just_table_map_set(heap, &table->entries, key, value);
    return true;
}

void just_table_set_metatable(JustObjTable* table, JustObjTable* metatable) {
    table->metatable = metatable;
}

JustObjTable* just_table_get_metatable(const JustObjTable* table) {
    return table->metatable;
}

void just_table_make_readonly(JustObjTable* table) {
    table->is_readonly = true;
}

JustObjFunction* just_function_new(JustHeap* heap) {
    JustObjFunction* fn = (JustObjFunction*)allocate_object(heap, sizeof(JustObjFunction), JUST_OBJ_FUNCTION);
    fn->arity = 0;
    fn->upvalue_count = 0;
    fn->name = nullptr;
    just_chunk_init(&fn->chunk);
    return fn;
}

JustObjClosure* just_closure_new(JustHeap* heap, JustObjFunction* function) {
    JustObjUpvalue** upvalues = nullptr;
    if (function->upvalue_count > 0) {
        upvalues = JUST_ALLOCATE(heap, JustObjUpvalue*, function->upvalue_count);
        for (uint16_t i = 0; i < function->upvalue_count; i++) {
            upvalues[i] = nullptr;
        }
    }
    JustObjClosure* closure = (JustObjClosure*)allocate_object(heap, sizeof(JustObjClosure), JUST_OBJ_CLOSURE);
    closure->function = function;
    closure->upvalues = upvalues;
    closure->upvalue_count = function->upvalue_count;
    closure->module_env = nullptr;
    closure->module_exports = nullptr;
    closure->module_dir = nullptr;
    return closure;
}

JustObjUpvalue* just_upvalue_new(JustHeap* heap, JustValue* slot) {
    JustObjUpvalue* uv = (JustObjUpvalue*)allocate_object(heap, sizeof(JustObjUpvalue), JUST_OBJ_UPVALUE);
    uv->location = slot;
    uv->closed = JUST_NIL();
    uv->next = nullptr;
    return uv;
}

JustObjNative* just_native_new(JustHeap* heap, JustNativeFn function, JustObjString* name) {
    JustObjNative* native = (JustObjNative*)allocate_object(heap, sizeof(JustObjNative), JUST_OBJ_NATIVE);
    native->function = function;
    native->name = name;
    return native;
}

const char* just_value_type_name(JustValue value) {
    switch (value.type) {
        case JUST_VAL_NIL:
            return "nil";
        case JUST_VAL_BOOL:
            return "boolean";
        case JUST_VAL_NUMBER:
            return "number";
        case JUST_VAL_OBJ:
            switch (JUST_OBJ_TYPE(value)) {
                case JUST_OBJ_STRING:
                    return "string";
                case JUST_OBJ_TABLE:
                    return "table";
                case JUST_OBJ_FUNCTION:
                case JUST_OBJ_CLOSURE:
                case JUST_OBJ_NATIVE:
                    return "function";
                case JUST_OBJ_THREAD:
                    return "thread";
                case JUST_OBJ_UPVALUE:
                    return "upvalue";
            }
            break;
    }
    return "unknown";
}

const char* just_value_typeof_name(JustHeap* heap, JustValue value) {
    if (JUST_IS_TABLE(value)) {
        JustObjTable* table = JUST_AS_TABLE(value);
        if (table->metatable != nullptr) {
            JustObjString* type_key = just_string_from_cstr(heap, "__type");
            JustValue custom_type = JUST_NIL();
            if (just_table_rawget(table->metatable, JUST_OBJ(type_key), &custom_type) &&
                JUST_IS_STRING(custom_type)) {
                return JUST_AS_CSTRING(custom_type);
            }
        }
    }
    return just_value_type_name(value);
}

void just_obj_print(JustValue value) {
    switch (JUST_OBJ_TYPE(value)) {
        case JUST_OBJ_STRING:
            printf("%s", JUST_AS_CSTRING(value));
            break;
        case JUST_OBJ_TABLE:
            printf("<table %p>", (void*)JUST_AS_OBJ(value));
            break;
        case JUST_OBJ_FUNCTION: {
            JustObjFunction* fn = JUST_AS_FUNCTION(value);
            if (fn->name == nullptr) {
                printf("<script>");
            } else {
                printf("<fn %s>", fn->name->chars);
            }
            break;
        }
        case JUST_OBJ_CLOSURE: {
            JustObjFunction* fn = JUST_AS_CLOSURE(value)->function;
            if (fn->name == nullptr) {
                printf("<fn anonymous>");
            } else {
                printf("<fn %s>", fn->name->chars);
            }
            break;
        }
        case JUST_OBJ_NATIVE: {
            JustObjNative* nat = JUST_AS_NATIVE(value);
            printf("<native %s>", nat->name != nullptr ? nat->name->chars : "fn");
            break;
        }
        case JUST_OBJ_THREAD:
            printf("<thread %p>", (void*)JUST_AS_OBJ(value));
            break;
        case JUST_OBJ_UPVALUE:
            printf("<upvalue %p>", (void*)JUST_AS_OBJ(value));
            break;
    }
}

void just_obj_free(JustHeap* heap, JustObj* obj) {
    switch (obj->type) {
        case JUST_OBJ_STRING: {
            JustObjString* str = (JustObjString*)obj;
            size_t alloc_size = sizeof(JustObjString) + str->length + 1;
            (void)just_reallocate(heap, str, alloc_size, 0);
            break;
        }
        case JUST_OBJ_TABLE: {
            JustObjTable* table = (JustObjTable*)obj;
            just_table_map_free(heap, &table->entries);
            JUST_FREE(heap, JustObjTable, table);
            break;
        }
        case JUST_OBJ_FUNCTION: {
            JustObjFunction* fn = (JustObjFunction*)obj;
            just_chunk_free(heap, &fn->chunk);
            JUST_FREE(heap, JustObjFunction, fn);
            break;
        }
        case JUST_OBJ_CLOSURE: {
            JustObjClosure* closure = (JustObjClosure*)obj;
            JUST_FREE_ARRAY(heap, JustObjUpvalue*, closure->upvalues, closure->upvalue_count);
            JUST_FREE(heap, JustObjClosure, closure);
            break;
        }
        case JUST_OBJ_UPVALUE: {
            JUST_FREE(heap, JustObjUpvalue, (JustObjUpvalue*)obj);
            break;
        }
        case JUST_OBJ_NATIVE: {
            JUST_FREE(heap, JustObjNative, (JustObjNative*)obj);
            break;
        }
        case JUST_OBJ_THREAD: {
            JustObjThread* thread = (JustObjThread*)obj;
            JUST_FREE_ARRAY(heap, JustValue, thread->stack, thread->stack_capacity);
            JUST_FREE(heap, JustObjThread, thread);
            break;
        }
    }
}
