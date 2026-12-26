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

static inline bool value_to_array_index(JustValue key, size_t* out_idx) {
    if (!JUST_IS_NUMBER(key)) {
        return false;
    }
    double d = JUST_AS_NUMBER(key);
    if (d >= 0.0 && d < (double)(1u << 26)) {
        size_t idx = (size_t)d;
        if ((double)idx == d) {
            *out_idx = idx;
            return true;
        }
    }
    return false;
}

static void grow_table_array(JustHeap* heap, JustObjTable* table, size_t new_cap) {
    size_t old_cap = table->array_capacity;
    JustValue* new_arr = JUST_GROW_ARRAY(heap, JustValue, table->array, old_cap, new_cap);
    if (new_arr == nullptr) {
        return; // OOM
    }
    for (size_t i = old_cap; i < new_cap; i++) {
        new_arr[i] = JUST_NIL();
    }
    table->array = new_arr;
    table->array_capacity = new_cap;

    // Migrate any integer keys in [old_cap, new_cap) from hash part into array[].
    if (table->entries.live_count > 0) {
        for (size_t i = 0; i < table->entries.capacity; i++) {
            JustTableEntry* e = &table->entries.entries[i];
            size_t kidx = 0;
            if (!JUST_IS_NIL(e->key) && value_to_array_index(e->key, &kidx) &&
                kidx >= old_cap && kidx < new_cap) {
                if (!JUST_IS_NIL(e->value)) {
                    table->array[kidx] = e->value;
                    table->array_live++;
                }
                e->key = JUST_NIL();
                e->value = JUST_BOOL(true); // tombstone
                table->entries.live_count--;
            }
        }
    }
}

JustObjTable* just_table_new(JustHeap* heap) {
    JustObjTable* table = (JustObjTable*)allocate_object(heap, sizeof(JustObjTable), JUST_OBJ_TABLE);
    table->array = nullptr;
    table->array_capacity = 0;
    table->array_live = 0;
    just_table_map_init(&table->entries);
    table->metatable = nullptr;
    table->is_readonly = false;
    table->gc_finalized = false;
    return table;
}

bool just_table_rawget(const JustObjTable* table, JustValue key, JustValue* out_value) {
    size_t idx = 0;
    if (value_to_array_index(key, &idx)) {
        if (idx < table->array_capacity) {
            JustValue v = table->array[idx];
            if (!JUST_IS_NIL(v)) {
                if (out_value != nullptr) {
                    *out_value = v;
                }
                return true;
            }
            return false;
        }
    }
    return just_table_map_get(&table->entries, key, out_value);
}

bool just_table_rawset(JustHeap* heap, JustObjTable* table, JustValue key, JustValue value) {
    if (table->is_readonly) {
        return false;
    }
    size_t idx = 0;
    if (value_to_array_index(key, &idx)) {
        if (idx < table->array_capacity) {
            bool was_nil = JUST_IS_NIL(table->array[idx]);
            bool is_nil = JUST_IS_NIL(value);
            table->array[idx] = value;
            if (was_nil && !is_nil) {
                table->array_live++;
            } else if (!was_nil && is_nil) {
                table->array_live--;
            }
            return true;
        }
        if (!JUST_IS_NIL(value) &&
            (idx == table->array_capacity ||
             (table->array_capacity == 0 && idx < 16) ||
             (table->array_capacity > 0 && idx < table->array_capacity * 2))) {
            size_t new_cap = table->array_capacity < 8 ? 8 : table->array_capacity * 2;
            while (new_cap <= idx) {
                new_cap *= 2;
            }
            grow_table_array(heap, table, new_cap);
            if (idx < table->array_capacity) {
                bool was_nil = JUST_IS_NIL(table->array[idx]);
                table->array[idx] = value;
                if (was_nil) {
                    table->array_live++;
                }
                return true;
            }
            return false;
        }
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

void just_table_clear(JustObjTable* table) {
    for (size_t i = 0; i < table->array_capacity; i++) {
        table->array[i] = JUST_NIL();
    }
    table->array_live = 0;
    just_table_map_clear(&table->entries);
}

size_t just_table_array_len(const JustObjTable* table) {
    size_t n = 0;
    while (n < table->array_capacity && !JUST_IS_NIL(table->array[n])) {
        n++;
    }
    if (n == table->array_capacity && table->entries.live_count > 0) {
        JustValue dummy = JUST_NIL();
        while (just_table_map_get(&table->entries, JUST_NUMBER((double)n), &dummy)) {
            n++;
        }
    }
    return n;
}

size_t just_table_total_live(const JustObjTable* table) {
    return table->array_live + table->entries.live_count;
}

JustObjFunction* just_function_new(JustHeap* heap) {
    JustObjFunction* fn = (JustObjFunction*)allocate_object(heap, sizeof(JustObjFunction), JUST_OBJ_FUNCTION);
    fn->arity = 0;
    fn->is_variadic = false;
    fn->has_defaults = false;
    fn->upvalue_count = 0;
    fn->name = nullptr;
    fn->source_name = nullptr;
    fn->param_names = nullptr;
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
    native->host_trampoline = nullptr;
    native->host_fn = nullptr;
    return native;
}

JustObjNative* just_host_native_new(
    JustHeap* heap,
    JustHostTrampolineFn trampoline,
    void* host_fn,
    JustObjString* name
) {
    JustObjNative* native = (JustObjNative*)allocate_object(heap, sizeof(JustObjNative), JUST_OBJ_NATIVE);
    native->function = nullptr;
    native->name = name;
    native->host_trampoline = trampoline;
    native->host_fn = host_fn;
    return native;
}

JustObjUserdata* just_userdata_new(
    JustHeap* heap,
    uint32_t type_id,
    void* ptr,
    JustUserdataDestructor destructor,
    JustObjTable* metatable
) {
    JustObjUserdata* ud = (JustObjUserdata*)allocate_object(heap, sizeof(JustObjUserdata), JUST_OBJ_USERDATA);
    ud->type_id = type_id;
    ud->ptr = ptr;
    ud->destructor = destructor;
    ud->metatable = metatable;
    return ud;
}

JustObjOverload* just_overload_new(JustHeap* heap, JustObjString* name) {
    JustObjOverload* ov = (JustObjOverload*)allocate_object(heap, sizeof(JustObjOverload), JUST_OBJ_OVERLOAD);
    ov->name = name;
    for (size_t i = 0; i < JUST_OVERLOAD_FAST_ARITY; i++) {
        ov->exact[i] = nullptr;
    }
    ov->extra_exact = nullptr;
    ov->extra_arities = nullptr;
    ov->extra_count = 0;
    ov->extra_capacity = 0;
    ov->variadics = nullptr;
    ov->variadic_count = 0;
    ov->variadic_capacity = 0;
    return ov;
}

bool just_overload_register(JustHeap* heap, JustObjOverload* ov, JustObjClosure* closure) {
    JustObjFunction* fn = closure->function;
    if (fn->is_variadic) {
        uint8_t min_arity = (uint8_t)(fn->arity > 0 ? fn->arity - 1 : 0);
        for (size_t i = 0; i < ov->variadic_count; i++) {
            JustObjFunction* existing = ov->variadics[i]->function;
            uint8_t ex_min = (uint8_t)(existing->arity > 0 ? existing->arity - 1 : 0);
            if (ex_min == min_arity) {
                ov->variadics[i] = closure;
                return true;
            }
        }
        if (ov->variadic_count + 1 > ov->variadic_capacity) {
            size_t old_cap = ov->variadic_capacity;
            size_t new_cap = JUST_GROW_CAPACITY(old_cap);
            ov->variadics = JUST_GROW_ARRAY(heap, JustObjClosure*, ov->variadics, old_cap, new_cap);
            ov->variadic_capacity = new_cap;
        }
        ov->variadics[ov->variadic_count++] = closure;
        return true;
    }

    uint8_t arity = fn->arity;
    if (arity < JUST_OVERLOAD_FAST_ARITY) {
        ov->exact[arity] = closure;
        return true;
    }

    for (size_t i = 0; i < ov->extra_count; i++) {
        if (ov->extra_arities[i] == arity) {
            ov->extra_exact[i] = closure;
            return true;
        }
    }
    if (ov->extra_count + 1 > ov->extra_capacity) {
        size_t old_cap = ov->extra_capacity;
        size_t new_cap = JUST_GROW_CAPACITY(old_cap);
        ov->extra_exact = JUST_GROW_ARRAY(heap, JustObjClosure*, ov->extra_exact, old_cap, new_cap);
        ov->extra_arities = JUST_GROW_ARRAY(heap, uint8_t, ov->extra_arities, old_cap, new_cap);
        ov->extra_capacity = new_cap;
    }
    ov->extra_exact[ov->extra_count] = closure;
    ov->extra_arities[ov->extra_count] = arity;
    ov->extra_count++;
    return true;
}

JustObjClosure* just_overload_resolve(const JustObjOverload* ov, uint8_t arg_count) {
    // 1. O(1) exact arity match
    if (arg_count < JUST_OVERLOAD_FAST_ARITY) {
        if (ov->exact[arg_count] != nullptr) {
            return ov->exact[arg_count];
        }
    } else {
        for (size_t i = 0; i < ov->extra_count; i++) {
            if (ov->extra_arities[i] == arg_count) {
                return ov->extra_exact[i];
            }
        }
    }

    // 2. Variadic fallback: choose most specific (highest min_arity <= arg_count)
    JustObjClosure* best = nullptr;
    int best_min = -1;
    for (size_t i = 0; i < ov->variadic_count; i++) {
        JustObjFunction* fn = ov->variadics[i]->function;
        int min_arity = fn->arity > 0 ? (int)(fn->arity - 1) : 0;
        if (min_arity <= (int)arg_count && min_arity > best_min) {
            best = ov->variadics[i];
            best_min = min_arity;
        }
    }
    return best;
}

const char* just_value_type_name(JustValue value) {
    if (JUST_IS_NIL(value)) {
        return "nil";
    }
    if (JUST_IS_BOOL(value)) {
        return "boolean";
    }
    if (JUST_IS_NUMBER(value)) {
        return "number";
    }
    if (JUST_IS_OBJ(value)) {
        switch (JUST_OBJ_TYPE(value)) {
            case JUST_OBJ_STRING:
                return "string";
            case JUST_OBJ_TABLE:
                return "table";
            case JUST_OBJ_FUNCTION:
            case JUST_OBJ_CLOSURE:
            case JUST_OBJ_NATIVE:
            case JUST_OBJ_OVERLOAD:
                return "function";
            case JUST_OBJ_THREAD:
                return "thread";
            case JUST_OBJ_USERDATA:
                return "userdata";
            case JUST_OBJ_UPVALUE:
                return "upvalue";
        }
    }
    return "unknown";
}

const char* just_value_typeof_name(JustHeap* heap, JustValue value) {
    JustObjTable* mt = nullptr;
    if (JUST_IS_TABLE(value)) {
        mt = JUST_AS_TABLE(value)->metatable;
    } else if (JUST_IS_USERDATA(value)) {
        mt = JUST_AS_USERDATA(value)->metatable;
    }
    if (mt != nullptr) {
        JustObjString* type_key = just_string_from_cstr(heap, "__type");
        JustValue custom_type = JUST_NIL();
        if (just_table_rawget(mt, JUST_OBJ(type_key), &custom_type) &&
            JUST_IS_STRING(custom_type)) {
            return JUST_AS_CSTRING(custom_type);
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
        case JUST_OBJ_OVERLOAD: {
            JustObjOverload* ov = JUST_AS_OVERLOAD(value);
            printf("<overload %s>", ov->name != nullptr ? ov->name->chars : "fn");
            break;
        }
        case JUST_OBJ_THREAD:
            printf("<thread %p>", (void*)JUST_AS_OBJ(value));
            break;
        case JUST_OBJ_USERDATA:
            printf("<userdata %p>", JUST_AS_USERDATA(value)->ptr);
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
            JUST_FREE_ARRAY(heap, JustValue, table->array, table->array_capacity);
            just_table_map_free(heap, &table->entries);
            JUST_FREE(heap, JustObjTable, table);
            break;
        }
        case JUST_OBJ_FUNCTION: {
            JustObjFunction* fn = (JustObjFunction*)obj;
            if (fn->param_names != nullptr) {
                JUST_FREE_ARRAY(heap, JustObjString*, fn->param_names, fn->arity);
            }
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
        case JUST_OBJ_OVERLOAD: {
            JustObjOverload* ov = (JustObjOverload*)obj;
            JUST_FREE_ARRAY(heap, JustObjClosure*, ov->extra_exact, ov->extra_capacity);
            JUST_FREE_ARRAY(heap, uint8_t, ov->extra_arities, ov->extra_capacity);
            JUST_FREE_ARRAY(heap, JustObjClosure*, ov->variadics, ov->variadic_capacity);
            JUST_FREE(heap, JustObjOverload, ov);
            break;
        }
        case JUST_OBJ_THREAD: {
            JustObjThread* thread = (JustObjThread*)obj;
            JUST_FREE_ARRAY(heap, JustValue, thread->stack, thread->stack_capacity);
            JUST_FREE(heap, JustObjThread, thread);
            break;
        }
        case JUST_OBJ_USERDATA: {
            JustObjUserdata* ud = (JustObjUserdata*)obj;
            if (ud->destructor != nullptr && ud->ptr != nullptr) {
                ud->destructor(ud->ptr);
                ud->ptr = nullptr;
            }
            JUST_FREE(heap, JustObjUserdata, ud);
            break;
        }
    }
}
