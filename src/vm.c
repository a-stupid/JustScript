#include "vm.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "compiler.h"
#include "gc.h"
#include "parser.h"
#include "std_lib.h"

enum : size_t {
    JUST_INITIAL_STACK_CAPACITY = 512,
};

static JustInterpretResult vm_run_until(JustVM* vm, size_t stop_frame_count, JustValue* out_result);

static void vm_gc_callback([[maybe_unused]] JustHeap* heap, void* userdata) {
    just_gc_collect((JustVM*)userdata);
}

void just_vm_gc_push_root(JustVM* vm, JustValue value) {
    if (vm->temp_root_count < JUST_TEMP_ROOTS_MAX) {
        vm->temp_roots[vm->temp_root_count++] = value;
    }
}

void just_vm_gc_pop_roots(JustVM* vm, size_t count) {
    if (count >= vm->temp_root_count) {
        vm->temp_root_count = 0;
    } else {
        vm->temp_root_count -= count;
    }
}

static JustObjThread* thread_new(JustHeap* heap) {
    JustObjThread* thread = (JustObjThread*)just_reallocate(heap, nullptr, 0, sizeof(JustObjThread));
    thread->obj.type = JUST_OBJ_THREAD;
    thread->obj.is_marked = false;
    thread->obj.next = heap->objects;
    heap->objects = &thread->obj;

    thread->stack_capacity = JUST_INITIAL_STACK_CAPACITY;
    thread->stack = JUST_ALLOCATE(heap, JustValue, thread->stack_capacity);
    thread->stack_top = thread->stack;
    thread->frame_count = 0;
    thread->open_upvalues = nullptr;
    return thread;
}

void just_vm_runtime_error(JustVM* vm, const char* fmt, ...) {
    JustObjThread* t = vm->current_thread;
    int line = 1;
    if (t != nullptr && t->frame_count > 0) {
        JustCallFrame* frame = &t->frames[t->frame_count - 1];
        const JustChunk* chunk = &frame->closure->function->chunk;
        if (frame->ip > chunk->code) {
            size_t offset = (size_t)(frame->ip - chunk->code - 1);
            if (offset < chunk->count) {
                line = chunk->lines[offset];
            }
        }
    }

    char body[200];
    va_list args;
    va_start(args, fmt);
    vsnprintf(body, sizeof(body), fmt, args);
    va_end(args);

    snprintf(vm->error_message, sizeof(vm->error_message), "[line %d] Runtime error: %s", line, body);
    if (t != nullptr && vm->pcall_depth == 0) {
        t->stack_top = t->stack;
        t->frame_count = 0;
        t->open_upvalues = nullptr;
    }
}

static void stack_ensure(JustVM* vm, size_t extra) {
    JustObjThread* t = vm->current_thread;
    size_t count = (size_t)(t->stack_top - t->stack);
    if (count + extra <= t->stack_capacity) {
        return;
    }

    size_t frame_offsets[JUST_FRAMES_MAX];
    for (size_t i = 0; i < t->frame_count; i++) {
        frame_offsets[i] = (size_t)(t->frames[i].slots - t->stack);
    }

    size_t old_cap = t->stack_capacity;
    size_t new_cap = old_cap;
    while (new_cap < count + extra) {
        new_cap = JUST_GROW_CAPACITY(new_cap);
    }

    JustValue* old_stack = t->stack;
    JustValue* new_stack = JUST_GROW_ARRAY(&vm->heap, JustValue, old_stack, old_cap, new_cap);
    t->stack = new_stack;
    t->stack_capacity = new_cap;
    t->stack_top = new_stack + count;

    for (size_t i = 0; i < t->frame_count; i++) {
        t->frames[i].slots = new_stack + frame_offsets[i];
    }
    for (JustObjUpvalue* uv = t->open_upvalues; uv != nullptr; uv = uv->next) {
        size_t offset = (size_t)(uv->location - old_stack);
        uv->location = new_stack + offset;
    }
}

void just_vm_push(JustVM* vm, JustValue value) {
    stack_ensure(vm, 1);
    *vm->current_thread->stack_top++ = value;
}

static JustValue stack_pop(JustObjThread* t) {
    return *(--t->stack_top);
}

static JustValue stack_peek(const JustObjThread* t, size_t distance) {
    return t->stack_top[-1 - (ptrdiff_t)distance];
}

static JustObjUpvalue* capture_upvalue(JustVM* vm, JustValue* local) {
    JustObjThread* t = vm->current_thread;
    JustObjUpvalue* prev = nullptr;
    JustObjUpvalue* uv = t->open_upvalues;
    while (uv != nullptr && uv->location > local) {
        prev = uv;
        uv = uv->next;
    }

    if (uv != nullptr && uv->location == local) {
        return uv;
    }

    JustObjUpvalue* created = just_upvalue_new(&vm->heap, local);
    created->next = uv;
    if (prev == nullptr) {
        t->open_upvalues = created;
    } else {
        prev->next = created;
    }
    return created;
}

static void close_upvalues(JustObjThread* t, JustValue* last) {
    while (t->open_upvalues != nullptr && t->open_upvalues->location >= last) {
        JustObjUpvalue* uv = t->open_upvalues;
        uv->closed = *uv->location;
        uv->location = &uv->closed;
        t->open_upvalues = uv->next;
    }
}

// --- Metamethod lookup helpers ---

static bool get_metamethod(JustVM* vm, JustValue value, const char* name, JustValue* out_mm) {
    if (!JUST_IS_TABLE(value)) {
        return false;
    }
    JustObjTable* mt = JUST_AS_TABLE(value)->metatable;
    if (mt == nullptr) {
        return false;
    }
    JustObjString* key = just_string_from_cstr(&vm->heap, name);
    return just_table_rawget(mt, JUST_OBJ(key), out_mm);
}

static bool get_binary_metamethod(JustVM* vm, JustValue a, JustValue b, const char* name, JustValue* out_mm) {
    if (get_metamethod(vm, a, name, out_mm)) {
        return true;
    }
    return get_metamethod(vm, b, name, out_mm);
}

// --- Call machinery ---

static bool call_closure(JustVM* vm, JustObjClosure* closure, uint8_t arg_count, uint8_t expected_results) {
    JustObjThread* t = vm->current_thread;
    if (t->frame_count >= JUST_FRAMES_MAX) {
        just_vm_runtime_error(vm, "Stack overflow (max call depth %zu).", JUST_FRAMES_MAX);
        return false;
    }

    uint8_t arity = closure->function->arity;
    if (arg_count < arity) {
        stack_ensure(vm, (size_t)(arity - arg_count));
        for (uint8_t i = arg_count; i < arity; i++) {
            *t->stack_top++ = JUST_NIL();
        }
    } else if (arg_count > arity) {
        t->stack_top -= (arg_count - arity);
    }

    JustCallFrame* frame = &t->frames[t->frame_count++];
    frame->closure = closure;
    frame->ip = closure->function->chunk.code;
    frame->slots = t->stack_top - arity - 1;
    frame->expected_results = expected_results;
    return true;
}

static bool call_value_depth(JustVM* vm, JustValue callee, uint8_t arg_count, uint8_t expected_results, int depth) {
    if (depth > JUST_MAX_METATABLE_DEPTH) {
        just_vm_runtime_error(vm, "__call metatable chain too deep (max %d).", JUST_MAX_METATABLE_DEPTH);
        return false;
    }

    JustObjThread* t = vm->current_thread;
    if (JUST_IS_OBJ(callee)) {
        switch (JUST_OBJ_TYPE(callee)) {
            case JUST_OBJ_CLOSURE:
                return call_closure(vm, JUST_AS_CLOSURE(callee), arg_count, expected_results);

            case JUST_OBJ_NATIVE: {
                JustNativeFn fn = JUST_AS_NATIVE(callee)->function;
                size_t base_offset = (size_t)((t->stack_top - arg_count - 1) - t->stack);
                int ret_count = fn(vm, (int)arg_count, t->stack_top - arg_count);
                if (ret_count < 0) {
                    return false;
                }
                // Re-fetch stack pointers in case native pushed values and grew the stack.
                JustValue* ret_base = t->stack_top - ret_count;
                JustValue temp[32];
                int copy_n = ret_count < (int)expected_results ? ret_count : (int)expected_results;
                if (copy_n > 32) copy_n = 32;
                for (int i = 0; i < copy_n; i++) {
                    temp[i] = ret_base[i];
                }
                t->stack_top = t->stack + base_offset;
                for (uint8_t i = 0; i < expected_results; i++) {
                    just_vm_push(vm, (int)i < copy_n ? temp[i] : JUST_NIL());
                }
                return true;
            }

            case JUST_OBJ_TABLE: {
                JustValue mm = JUST_NIL();
                if (get_metamethod(vm, callee, "__call", &mm)) {
                    // Transform [callee, a0..a_{n-1}] -> [mm, callee, a0..a_{n-1}]
                    stack_ensure(vm, 1);
                    JustValue* base = t->stack_top - arg_count - 1;
                    memmove(base + 1, base, sizeof(JustValue) * (size_t)(arg_count + 1));
                    base[0] = mm;
                    t->stack_top++;
                    return call_value_depth(vm, mm, (uint8_t)(arg_count + 1), expected_results, depth + 1);
                }
                break;
            }

            default:
                break;
        }
    }

    JustObjString* tname = just_vm_typeof(vm, callee);
    just_vm_runtime_error(vm, "Attempt to call a %s value.", tname->chars);
    return false;
}

bool just_vm_call_sync(
    JustVM* vm,
    JustValue callee,
    uint8_t arg_count,
    const JustValue* args,
    JustValue* out_result
) {
    JustObjThread* t = vm->current_thread;
    size_t base_frames = t->frame_count;

    just_vm_push(vm, callee);
    for (uint8_t i = 0; i < arg_count; i++) {
        just_vm_push(vm, args[i]);
    }

    if (!call_value_depth(vm, callee, arg_count, 1, 0)) {
        return false;
    }

    if (t->frame_count == base_frames) {
        // Native call already completed synchronously and pushed 1 result.
        JustValue res = stack_pop(t);
        if (out_result != nullptr) {
            *out_result = res;
        }
        return true;
    }

    JustInterpretResult status = vm_run_until(vm, base_frames, nullptr);
    if (status != JUST_INTERPRET_OK) {
        return false;
    }

    JustValue res = stack_pop(t);
    if (out_result != nullptr) {
        *out_result = res;
    }
    return true;
}

// --- typeof & tostring (with __type and __tostring) ---

JustObjString* just_vm_typeof(JustVM* vm, JustValue value) {
    JustValue mm = JUST_NIL();
    if (get_metamethod(vm, value, "__type", &mm)) {
        if (JUST_IS_STRING(mm)) {
            return JUST_AS_STRING(mm);
        }
        JustValue res = JUST_NIL();
        if (just_vm_call_sync(vm, mm, 1, &value, &res) && JUST_IS_STRING(res)) {
            return JUST_AS_STRING(res);
        }
    }
    return just_string_from_cstr(&vm->heap, just_value_type_name(value));
}

JustObjString* just_vm_tostring(JustVM* vm, JustValue value) {
    JustValue mm = JUST_NIL();
    if (get_metamethod(vm, value, "__tostring", &mm)) {
        JustValue res = JUST_NIL();
        if (just_vm_call_sync(vm, mm, 1, &value, &res)) {
            if (JUST_IS_STRING(res)) {
                return JUST_AS_STRING(res);
            }
            return just_vm_tostring(vm, res);
        }
        return nullptr;
    }

    if (JUST_IS_STRING(value)) {
        return JUST_AS_STRING(value);
    }
    if (JUST_IS_NIL(value)) {
        return just_string_from_cstr(&vm->heap, "nil");
    }
    if (JUST_IS_BOOL(value)) {
        return just_string_from_cstr(&vm->heap, JUST_AS_BOOL(value) ? "true" : "false");
    }

    char buf[96];
    if (JUST_IS_NUMBER(value)) {
        int n = snprintf(buf, sizeof(buf), "%.14g", JUST_AS_NUMBER(value));
        return just_string_copy(&vm->heap, buf, n > 0 ? (size_t)n : 0);
    }

    // For tables without __tostring, display `<__type 0x...>` if __type is set!
    JustObjString* tname = just_vm_typeof(vm, value);
    int n = snprintf(buf, sizeof(buf), "<%s %p>", tname->chars, (void*)JUST_AS_OBJ(value));
    return just_string_copy(&vm->heap, buf, n > 0 ? (size_t)n : 0);
}

// --- Table get/set with __index / __newindex / readonly ---

static bool table_get(JustVM* vm, JustValue target, JustValue key, JustValue* out_val) {
    JustValue cur = target;
    for (int depth = 0; depth <= JUST_MAX_METATABLE_DEPTH; depth++) {
        if (!JUST_IS_TABLE(cur)) {
            JustObjString* tname = just_vm_typeof(vm, cur);
            just_vm_runtime_error(vm, "Attempt to index a %s value.", tname->chars);
            return false;
        }
        JustObjTable* tbl = JUST_AS_TABLE(cur);
        if (just_table_rawget(tbl, key, out_val)) {
            return true;
        }

        JustValue mm = JUST_NIL();
        if (!get_metamethod(vm, cur, "__index", &mm)) {
            *out_val = JUST_NIL();
            return true;
        }

        if (JUST_IS_TABLE(mm)) {
            cur = mm;
            continue;
        }

        JustValue args[2] = { cur, key };
        return just_vm_call_sync(vm, mm, 2, args, out_val);
    }

    just_vm_runtime_error(vm, "__index metatable chain too deep (max %d).", JUST_MAX_METATABLE_DEPTH);
    return false;
}

static bool table_set(JustVM* vm, JustValue target, JustValue key, JustValue value) {
    JustValue cur = target;
    for (int depth = 0; depth <= JUST_MAX_METATABLE_DEPTH; depth++) {
        if (!JUST_IS_TABLE(cur)) {
            JustObjString* tname = just_vm_typeof(vm, cur);
            just_vm_runtime_error(vm, "Attempt to index a %s value.", tname->chars);
            return false;
        }

        JustObjTable* tbl = JUST_AS_TABLE(cur);
        if (tbl->is_readonly) {
            just_vm_runtime_error(vm, "Attempt to modify a readonly table.");
            return false;
        }

        JustValue existing = JUST_NIL();
        if (just_table_rawget(tbl, key, &existing)) {
            (void)just_table_rawset(&vm->heap, tbl, key, value);
            return true;
        }

        JustValue mm = JUST_NIL();
        if (!get_metamethod(vm, cur, "__newindex", &mm)) {
            (void)just_table_rawset(&vm->heap, tbl, key, value);
            return true;
        }

        if (JUST_IS_TABLE(mm)) {
            cur = mm;
            continue;
        }

        JustValue args[3] = { cur, key, value };
        return just_vm_call_sync(vm, mm, 3, args, nullptr);
    }

    just_vm_runtime_error(vm, "__newindex metatable chain too deep (max %d).", JUST_MAX_METATABLE_DEPTH);
    return false;
}

// --- Built-in Native Functions ---

static int native_print(JustVM* vm, int arg_count, JustValue* args) {
    for (int i = 0; i < arg_count; i++) {
        if (i > 0) {
            printf("\t");
        }
        JustObjString* s = just_vm_tostring(vm, args[i]);
        if (s == nullptr) {
            return -1;
        }
        printf("%s", s->chars);
    }
    printf("\n");
    return 0;
}

static int native_tostring(JustVM* vm, int arg_count, JustValue* args) {
    JustValue v = arg_count > 0 ? args[0] : JUST_NIL();
    JustObjString* s = just_vm_tostring(vm, v);
    if (s == nullptr) {
        return -1;
    }
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int native_type(JustVM* vm, int arg_count, JustValue* args) {
    JustValue v = arg_count > 0 ? args[0] : JUST_NIL();
    JustObjString* s = just_string_from_cstr(&vm->heap, just_value_type_name(v));
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int native_typeof(JustVM* vm, int arg_count, JustValue* args) {
    JustValue v = arg_count > 0 ? args[0] : JUST_NIL();
    JustObjString* s = just_vm_typeof(vm, v);
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int native_setmetatable(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 2 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "setmetatable expects (table, table|nil).");
        return -1;
    }
    if (!JUST_IS_TABLE(args[1]) && !JUST_IS_NIL(args[1])) {
        just_vm_runtime_error(vm, "setmetatable: second argument must be a table or nil.");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(args[0]);
    JustObjTable* mt = JUST_IS_TABLE(args[1]) ? JUST_AS_TABLE(args[1]) : nullptr;
    just_table_set_metatable(tbl, mt);
    just_vm_push(vm, args[0]);
    return 1;
}

static int native_getmetatable(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustObjTable* mt = just_table_get_metatable(JUST_AS_TABLE(args[0]));
    just_vm_push(vm, mt != nullptr ? JUST_OBJ(mt) : JUST_NIL());
    return 1;
}

static int native_rawget(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 2 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "rawget expects (table, key).");
        return -1;
    }
    JustValue out = JUST_NIL();
    (void)just_table_rawget(JUST_AS_TABLE(args[0]), args[1], &out);
    just_vm_push(vm, out);
    return 1;
}

static int native_rawset(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 3 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "rawset expects (table, key, value).");
        return -1;
    }
    JustObjTable* tbl = JUST_AS_TABLE(args[0]);
    if (!just_table_rawset(&vm->heap, tbl, args[1], args[2])) {
        just_vm_runtime_error(vm, "Attempt to modify a readonly table via rawset.");
        return -1;
    }
    just_vm_push(vm, args[0]);
    return 1;
}

static int native_assert(JustVM* vm, int arg_count, JustValue* args) {
    JustValue cond = arg_count > 0 ? args[0] : JUST_NIL();
    if (just_value_is_falsy(cond)) {
        if (arg_count > 1) {
            JustObjString* msg = just_vm_tostring(vm, args[1]);
            just_vm_runtime_error(vm, "Assertion failed: %s", msg != nullptr ? msg->chars : "");
        } else {
            just_vm_runtime_error(vm, "Assertion failed.");
        }
        return -1;
    }
    just_vm_push(vm, cond);
    return 1;
}

static int native_rawequal(JustVM* vm, int arg_count, JustValue* args) {
    JustValue a = arg_count > 0 ? args[0] : JUST_NIL();
    JustValue b = arg_count > 1 ? args[1] : JUST_NIL();
    just_vm_push(vm, JUST_BOOL(just_values_equal(a, b)));
    return 1;
}

static int native_pairs_next(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustObjTable* state = JUST_AS_TABLE(args[0]);
    JustObjString* k_t = just_string_from_cstr(&vm->heap, "_t");
    JustObjString* k_i = just_string_from_cstr(&vm->heap, "_i");
    JustValue tv = JUST_NIL();
    JustValue iv = JUST_NIL();
    if (!just_table_rawget(state, JUST_OBJ(k_t), &tv) || !JUST_IS_TABLE(tv) ||
        !just_table_rawget(state, JUST_OBJ(k_i), &iv) || !JUST_IS_NUMBER(iv)) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    JustObjTable* target = JUST_AS_TABLE(tv);
    size_t idx = (size_t)JUST_AS_NUMBER(iv);
    while (idx < target->entries.capacity) {
        JustTableEntry* e = &target->entries.entries[idx++];
        if (!JUST_IS_NIL(e->key)) {
            (void)just_table_rawset(&vm->heap, state, JUST_OBJ(k_i), JUST_NUMBER((double)idx));
            just_vm_push(vm, e->key);
            just_vm_push(vm, e->value);
            return 2;
        }
    }

    just_vm_push(vm, JUST_NIL());
    return 1;
}

static int native_ipairs_next(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustObjTable* state = JUST_AS_TABLE(args[0]);
    JustObjString* k_t = just_string_from_cstr(&vm->heap, "_t");
    JustObjString* k_i = just_string_from_cstr(&vm->heap, "_i");
    JustValue tv = JUST_NIL();
    JustValue iv = JUST_NIL();
    if (!just_table_rawget(state, JUST_OBJ(k_t), &tv) || !JUST_IS_TABLE(tv) ||
        !just_table_rawget(state, JUST_OBJ(k_i), &iv) || !JUST_IS_NUMBER(iv)) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    JustObjTable* target = JUST_AS_TABLE(tv);
    double idx = JUST_AS_NUMBER(iv);
    JustValue val = JUST_NIL();
    if (just_table_rawget(target, JUST_NUMBER(idx), &val)) {
        (void)just_table_rawset(&vm->heap, state, JUST_OBJ(k_i), JUST_NUMBER(idx + 1.0));
        just_vm_push(vm, JUST_NUMBER(idx));
        just_vm_push(vm, val);
        return 2;
    }

    just_vm_push(vm, JUST_NIL());
    return 1;
}

static int native_pairs(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "pairs expects a table.");
        return -1;
    }
    vm->heap.gc_suppress_depth++;
    JustObjTable* state = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_t")), args[0]);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_i")), JUST_NUMBER(0));
    just_table_set_metatable(state, vm->pairs_mt);
    just_vm_push(vm, JUST_OBJ(state));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static int native_ipairs(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_TABLE(args[0])) {
        just_vm_runtime_error(vm, "ipairs expects a table.");
        return -1;
    }
    vm->heap.gc_suppress_depth++;
    JustObjTable* state = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_t")), args[0]);
    (void)just_table_rawset(&vm->heap, state, JUST_OBJ(just_string_from_cstr(&vm->heap, "_i")), JUST_NUMBER(0));
    just_table_set_metatable(state, vm->ipairs_mt);
    just_vm_push(vm, JUST_OBJ(state));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static int native_collectgarbage(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count > 0 && JUST_IS_STRING(args[0]) && strcmp(JUST_AS_CSTRING(args[0]), "count") == 0) {
        just_vm_push(vm, JUST_NUMBER((double)vm->heap.bytes_allocated));
        return 1;
    }
    just_gc_collect(vm);
    just_vm_push(vm, JUST_NUMBER((double)vm->heap.bytes_allocated));
    return 1;
}

static int native_error(JustVM* vm, int arg_count, JustValue* args) {
    JustValue err = arg_count > 0 ? args[0] : JUST_OBJ(just_string_from_cstr(&vm->heap, "error"));
    vm->error_value = err;
    JustObjString* msg = just_vm_tostring(vm, err);
    just_vm_runtime_error(vm, "%s", msg != nullptr ? msg->chars : "error");
    return -1;
}

static int native_pcall(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1) {
        just_vm_runtime_error(vm, "pcall expects at least 1 argument (function).");
        return -1;
    }
    JustObjThread* t = vm->current_thread;
    size_t saved_frames = t->frame_count;
    size_t saved_stack_offset = (size_t)(t->stack_top - t->stack);
    size_t saved_temp_roots = vm->temp_root_count;

    JustValue callee = args[0];
    int call_argc = arg_count - 1;
    JustValue call_args[32];
    if (call_argc > 32) call_argc = 32;
    for (int i = 0; i < call_argc; i++) {
        call_args[i] = args[i + 1];
    }

    vm->error_value = JUST_NIL();
    vm->pcall_depth++;
    JustValue result = JUST_NIL();
    bool ok = just_vm_call_sync(vm, callee, (uint8_t)call_argc, call_args, &result);
    vm->pcall_depth--;

    if (ok) {
        just_vm_push(vm, JUST_BOOL(true));
        just_vm_push(vm, result);
        return 2;
    }

    // Unwind to saved call state cleanly.
    close_upvalues(t, t->stack + saved_stack_offset);
    t->frame_count = saved_frames;
    t->stack_top = t->stack + saved_stack_offset;
    vm->temp_root_count = saved_temp_roots;

    JustValue err_val = !JUST_IS_NIL(vm->error_value)
        ? vm->error_value
        : JUST_OBJ(just_string_from_cstr(&vm->heap, vm->error_message));
    vm->error_value = JUST_NIL();
    vm->error_message[0] = '\0';

    just_vm_push(vm, JUST_BOOL(false));
    just_vm_push(vm, err_val);
    return 2;
}

static int native_xpcall(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 2) {
        just_vm_runtime_error(vm, "xpcall expects at least 2 arguments (function, handler).");
        return -1;
    }
    JustObjThread* t = vm->current_thread;
    size_t saved_frames = t->frame_count;
    size_t saved_stack_offset = (size_t)(t->stack_top - t->stack);
    size_t saved_temp_roots = vm->temp_root_count;

    JustValue callee = args[0];
    JustValue handler = args[1];
    int call_argc = arg_count - 2;
    JustValue call_args[32];
    if (call_argc > 32) call_argc = 32;
    for (int i = 0; i < call_argc; i++) {
        call_args[i] = args[i + 2];
    }

    just_vm_gc_push_root(vm, handler);
    vm->error_value = JUST_NIL();
    vm->pcall_depth++;
    JustValue result = JUST_NIL();
    bool ok = just_vm_call_sync(vm, callee, (uint8_t)call_argc, call_args, &result);
    vm->pcall_depth--;

    if (ok) {
        just_vm_gc_pop_roots(vm, 1);
        just_vm_push(vm, JUST_BOOL(true));
        just_vm_push(vm, result);
        return 2;
    }

    close_upvalues(t, t->stack + saved_stack_offset);
    t->frame_count = saved_frames;
    t->stack_top = t->stack + saved_stack_offset;
    vm->temp_root_count = saved_temp_roots;

    JustValue err_val = !JUST_IS_NIL(vm->error_value)
        ? vm->error_value
        : JUST_OBJ(just_string_from_cstr(&vm->heap, vm->error_message));
    vm->error_value = JUST_NIL();
    vm->error_message[0] = '\0';

    // Invoke error handler(err_val)
    JustValue handled = err_val;
    vm->pcall_depth++;
    bool h_ok = just_vm_call_sync(vm, handler, 1, &err_val, &handled);
    vm->pcall_depth--;
    if (!h_ok) {
        close_upvalues(t, t->stack + saved_stack_offset);
        t->frame_count = saved_frames;
        t->stack_top = t->stack + saved_stack_offset;
        handled = JUST_OBJ(just_string_from_cstr(&vm->heap, "error in error handler"));
        vm->error_message[0] = '\0';
    }

    just_vm_push(vm, JUST_BOOL(false));
    just_vm_push(vm, handled);
    return 2;
}

static int native_require(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1 || !JUST_IS_STRING(args[0])) {
        just_vm_runtime_error(vm, "require expects a module specifier string.");
        return -1;
    }
    JustValue exported = JUST_NIL();
    if (!just_stdlib_require(vm, JUST_AS_CSTRING(args[0]), &exported)) {
        return -1;
    }
    just_vm_push(vm, exported);
    return 1;
}

void just_vm_set_project_root(JustVM* vm, const char* root_dir) {
    vm->heap.gc_suppress_depth++;
    vm->project_root = just_string_from_cstr(&vm->heap, root_dir != nullptr ? root_dir : ".");
    vm->heap.gc_suppress_depth--;
}

void just_vm_define_native(JustVM* vm, const char* name, JustNativeFn function) {
    vm->heap.gc_suppress_depth++;
    JustObjString* name_str = just_string_from_cstr(&vm->heap, name);
    JustObjNative* native = just_native_new(&vm->heap, function, name_str);
    (void)just_table_map_set_keep_nil(&vm->heap, &vm->builtins->entries, JUST_OBJ(name_str), JUST_OBJ(native));
    vm->heap.gc_suppress_depth--;
}

void just_vm_init(JustVM* vm) {
    just_heap_init(&vm->heap);
    vm->heap.gc_suppress_depth++;

    vm->main_thread = thread_new(&vm->heap);
    vm->current_thread = vm->main_thread;
    vm->builtins = just_table_new(&vm->heap);
    vm->module_env = just_table_new(&vm->heap);
    vm->module_exports = just_table_new(&vm->heap);
    vm->modules = just_table_new(&vm->heap);
    vm->loading_sentinel = just_table_new(&vm->heap);
    vm->project_root = just_string_from_cstr(&vm->heap, ".");
    vm->gc_key_str = just_string_from_cstr(&vm->heap, "__gc");
    vm->temp_root_count = 0;
    vm->pcall_depth = 0;
    vm->error_value = JUST_NIL();
    vm->error_message[0] = '\0';

    // Shared iterator metatables for pairs() and ipairs()
    JustObjString* k_call = just_string_from_cstr(&vm->heap, "__call");
    vm->pairs_mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, vm->pairs_mt, JUST_OBJ(k_call),
                            JUST_OBJ(just_native_new(&vm->heap, native_pairs_next, k_call)));

    vm->ipairs_mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, vm->ipairs_mt, JUST_OBJ(k_call),
                            JUST_OBJ(just_native_new(&vm->heap, native_ipairs_next, k_call)));

    // Register core built-in functions.
    just_vm_define_native(vm, "assert", native_assert);
    just_vm_define_native(vm, "print", native_print);
    just_vm_define_native(vm, "tostring", native_tostring);
    just_vm_define_native(vm, "type", native_type);
    just_vm_define_native(vm, "typeof", native_typeof);
    just_vm_define_native(vm, "setmetatable", native_setmetatable);
    just_vm_define_native(vm, "getmetatable", native_getmetatable);
    just_vm_define_native(vm, "rawget", native_rawget);
    just_vm_define_native(vm, "rawset", native_rawset);
    just_vm_define_native(vm, "rawequal", native_rawequal);
    just_vm_define_native(vm, "pairs", native_pairs);
    just_vm_define_native(vm, "ipairs", native_ipairs);
    just_vm_define_native(vm, "collectgarbage", native_collectgarbage);
    just_vm_define_native(vm, "error", native_error);
    just_vm_define_native(vm, "pcall", native_pcall);
    just_vm_define_native(vm, "xpcall", native_xpcall);
    just_vm_define_native(vm, "require", native_require);

    vm->heap.on_gc = vm_gc_callback;
    vm->heap.gc_userdata = vm;
    vm->heap.gc_suppress_depth--;
}

void just_vm_free(JustVM* vm) {
    just_heap_free(&vm->heap);
    vm->main_thread = nullptr;
    vm->current_thread = nullptr;
    vm->builtins = nullptr;
    vm->module_env = nullptr;
    vm->module_exports = nullptr;
    vm->modules = nullptr;
    vm->loading_sentinel = nullptr;
    vm->project_root = nullptr;
    vm->pairs_mt = nullptr;
    vm->ipairs_mt = nullptr;
    vm->gc_key_str = nullptr;
    vm->temp_root_count = 0;
    vm->pcall_depth = 0;
    vm->error_value = JUST_NIL();
}

static bool concat_values(JustVM* vm) {
    JustObjThread* t = vm->current_thread;
    JustValue b = stack_pop(t);
    JustValue a = stack_pop(t);
    just_vm_gc_push_root(vm, a);
    just_vm_gc_push_root(vm, b);

    JustValue mm = JUST_NIL();
    if (get_binary_metamethod(vm, a, b, "__concat", &mm)) {
        JustValue args[2] = { a, b };
        JustValue res = JUST_NIL();
        bool ok = just_vm_call_sync(vm, mm, 2, args, &res);
        just_vm_gc_pop_roots(vm, 2);
        if (!ok) {
            return false;
        }
        just_vm_push(vm, res);
        return true;
    }

    JustObjString* sa = just_vm_tostring(vm, a);
    if (sa == nullptr) {
        just_vm_gc_pop_roots(vm, 2);
        return false;
    }
    just_vm_gc_push_root(vm, JUST_OBJ(sa));

    JustObjString* sb = just_vm_tostring(vm, b);
    if (sb == nullptr) {
        just_vm_gc_pop_roots(vm, 3);
        return false;
    }
    just_vm_gc_push_root(vm, JUST_OBJ(sb));

    size_t total = sa->length + sb->length;
    char* combined = JUST_ALLOCATE(&vm->heap, char, total + 1);
    if (sa->length > 0) memcpy(combined, sa->chars, sa->length);
    if (sb->length > 0) memcpy(combined + sa->length, sb->chars, sb->length);
    combined[total] = '\0';

    JustObjString* result = just_string_copy(&vm->heap, combined, total);
    JUST_FREE_ARRAY(&vm->heap, char, combined, total + 1);
    just_vm_gc_pop_roots(vm, 4);
    just_vm_push(vm, JUST_OBJ(result));
    return true;
}

static bool try_binary_mm(JustVM* vm, JustValue a, JustValue b, const char* mm_name, const char* op_label) {
    just_vm_gc_push_root(vm, a);
    just_vm_gc_push_root(vm, b);

    JustValue mm = JUST_NIL();
    if (get_binary_metamethod(vm, a, b, mm_name, &mm)) {
        JustValue args[2] = { a, b };
        JustValue res = JUST_NIL();
        bool ok = just_vm_call_sync(vm, mm, 2, args, &res);
        just_vm_gc_pop_roots(vm, 2);
        if (!ok) {
            return false;
        }
        just_vm_push(vm, res);
        return true;
    }
    JustObjString* ta = just_vm_typeof(vm, a);
    just_vm_gc_push_root(vm, JUST_OBJ(ta));
    JustObjString* tb = just_vm_typeof(vm, b);
    just_vm_runtime_error(vm, "Cannot %s %s and %s.", op_label, ta->chars, tb->chars);
    just_vm_gc_pop_roots(vm, 3);
    return false;
}

static JustInterpretResult vm_run_until(JustVM* vm, size_t stop_frame_count, JustValue* out_result) {
    JustObjThread* t = vm->current_thread;
    JustCallFrame* frame = &t->frames[t->frame_count - 1];

#define READ_BYTE() (*frame->ip++)
#define READ_SHORT() \
    (frame->ip += 2, (uint16_t)(((uint16_t)frame->ip[-2] << 8) | frame->ip[-1]))
#define READ_CONSTANT() (frame->closure->function->chunk.constants.values[READ_BYTE()])
#define READ_STRING()   JUST_AS_STRING(READ_CONSTANT())

#define BINARY_NUM_OP(op, mm_name, label)                                        \
    do {                                                                         \
        JustValue b = stack_pop(t);                                              \
        JustValue a = stack_pop(t);                                              \
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {                            \
            just_vm_push(vm, JUST_NUMBER(JUST_AS_NUMBER(a) op JUST_AS_NUMBER(b))); \
        } else {                                                                 \
            if (!try_binary_mm(vm, a, b, mm_name, label)) {                      \
                return JUST_INTERPRET_RUNTIME_ERROR;                             \
            }                                                                    \
            frame = &t->frames[t->frame_count - 1];                              \
        }                                                                        \
    } while (false)

#define BINARY_BIT_OP(op, mm_name, label)                                        \
    do {                                                                         \
        JustValue b = stack_pop(t);                                              \
        JustValue a = stack_pop(t);                                              \
        if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {                            \
            int64_t ia = (int64_t)JUST_AS_NUMBER(a);                             \
            int64_t ib = (int64_t)JUST_AS_NUMBER(b);                             \
            just_vm_push(vm, JUST_NUMBER((double)(ia op ib)));                   \
        } else {                                                                 \
            if (!try_binary_mm(vm, a, b, mm_name, label)) {                      \
                return JUST_INTERPRET_RUNTIME_ERROR;                             \
            }                                                                    \
            frame = &t->frames[t->frame_count - 1];                              \
        }                                                                        \
    } while (false)

    for (;;) {
        JustOpCode instruction = (JustOpCode)READ_BYTE();
        switch (instruction) {
            case OP_CONSTANT:
                just_vm_push(vm, READ_CONSTANT());
                break;
            case OP_CONSTANT_LONG: {
                uint16_t idx = READ_SHORT();
                just_vm_push(vm, frame->closure->function->chunk.constants.values[idx]);
                break;
            }
            case OP_NIL:   just_vm_push(vm, JUST_NIL()); break;
            case OP_TRUE:  just_vm_push(vm, JUST_BOOL(true)); break;
            case OP_FALSE: just_vm_push(vm, JUST_BOOL(false)); break;
            case OP_POP:   (void)stack_pop(t); break;
            case OP_DUP:   just_vm_push(vm, stack_peek(t, 0)); break;
            case OP_DUP2: {
                JustValue b = stack_peek(t, 0);
                JustValue a = stack_peek(t, 1);
                just_vm_push(vm, a);
                just_vm_push(vm, b);
                break;
            }

            case OP_GET_LOCAL: {
                uint8_t slot = READ_BYTE();
                just_vm_push(vm, frame->slots[slot]);
                break;
            }
            case OP_SET_LOCAL: {
                uint8_t slot = READ_BYTE();
                frame->slots[slot] = stack_peek(t, 0);
                break;
            }
            case OP_GET_UPVALUE: {
                uint8_t slot = READ_BYTE();
                just_vm_push(vm, *frame->closure->upvalues[slot]->location);
                break;
            }
            case OP_SET_UPVALUE: {
                uint8_t slot = READ_BYTE();
                *frame->closure->upvalues[slot]->location = stack_peek(t, 0);
                break;
            }
            case OP_GET_MODULE: {
                JustObjString* name = READ_STRING();
                JustObjTable* env = frame->closure->module_env != nullptr
                    ? frame->closure->module_env
                    : vm->module_env;
                JustValue val = JUST_NIL();
                if (!just_table_rawget(env, JUST_OBJ(name), &val) &&
                    !just_table_rawget(vm->builtins, JUST_OBJ(name), &val)) {
                    just_vm_runtime_error(vm, "Undefined variable '%s'.", name->chars);
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                just_vm_push(vm, val);
                break;
            }
            case OP_SET_MODULE: {
                JustObjString* name = READ_STRING();
                JustObjTable* env = frame->closure->module_env != nullptr
                    ? frame->closure->module_env
                    : vm->module_env;
                (void)just_table_map_set_keep_nil(&vm->heap, &env->entries, JUST_OBJ(name), stack_peek(t, 0));
                break;
            }
            case OP_EXPORT_PUBLIC: {
                JustObjString* name = READ_STRING();
                JustObjTable* exports = frame->closure->module_exports != nullptr
                    ? frame->closure->module_exports
                    : vm->module_exports;
                (void)just_table_map_set_keep_nil(&vm->heap, &exports->entries, JUST_OBJ(name), stack_peek(t, 0));
                break;
            }
            case OP_MAKE_READONLY: {
                JustValue top = stack_peek(t, 0);
                if (JUST_IS_TABLE(top)) {
                    just_table_make_readonly(JUST_AS_TABLE(top));
                }
                break;
            }

            case OP_NEW_TABLE: {
                JustObjTable* tbl = just_table_new(&vm->heap);
                just_vm_push(vm, JUST_OBJ(tbl));
                break;
            }
            case OP_INIT_FIELD: {
                JustValue val = stack_peek(t, 0);
                JustValue key = stack_peek(t, 1);
                JustObjTable* tbl = JUST_AS_TABLE(stack_peek(t, 2));
                (void)just_table_rawset(&vm->heap, tbl, key, val);
                (void)stack_pop(t);
                (void)stack_pop(t);
                break;
            }
            case OP_GET_TABLE: {
                JustValue key = stack_pop(t);
                JustValue obj = stack_pop(t);
                just_vm_gc_push_root(vm, obj);
                just_vm_gc_push_root(vm, key);
                JustValue val = JUST_NIL();
                bool ok = table_get(vm, obj, key, &val);
                just_vm_gc_pop_roots(vm, 2);
                if (!ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                just_vm_push(vm, val);
                break;
            }
            case OP_SET_TABLE: {
                JustValue val = stack_pop(t);
                JustValue key = stack_pop(t);
                JustValue obj = stack_pop(t);
                just_vm_gc_push_root(vm, obj);
                just_vm_gc_push_root(vm, key);
                just_vm_gc_push_root(vm, val);
                bool ok = table_set(vm, obj, key, val);
                just_vm_gc_pop_roots(vm, 3);
                if (!ok) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                just_vm_push(vm, val);
                break;
            }

            case OP_ADD: BINARY_NUM_OP(+, "__add", "add"); break;
            case OP_SUB: BINARY_NUM_OP(-, "__sub", "subtract"); break;
            case OP_MUL: BINARY_NUM_OP(*, "__mul", "multiply"); break;
            case OP_DIV: BINARY_NUM_OP(/, "__div", "divide"); break;
            case OP_MOD: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_NUMBER(fmod(JUST_AS_NUMBER(a), JUST_AS_NUMBER(b))));
                } else {
                    if (!try_binary_mm(vm, a, b, "__mod", "modulo")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_NEGATE: {
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a)) {
                    just_vm_push(vm, JUST_NUMBER(-JUST_AS_NUMBER(a)));
                } else {
                    JustValue mm = JUST_NIL();
                    if (get_metamethod(vm, a, "__unm", &mm)) {
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 1, &a, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        just_vm_push(vm, res);
                    } else {
                        JustObjString* ta = just_vm_typeof(vm, a);
                        just_vm_runtime_error(vm, "Cannot negate %s.", ta->chars);
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                }
                break;
            }
            case OP_NOT: {
                JustValue v = stack_pop(t);
                just_vm_push(vm, JUST_BOOL(just_value_is_falsy(v)));
                break;
            }
            case OP_LEN: {
                JustValue v = stack_pop(t);
                if (JUST_IS_STRING(v)) {
                    just_vm_push(vm, JUST_NUMBER((double)JUST_AS_STRING(v)->length));
                } else if (JUST_IS_TABLE(v)) {
                    JustValue mm = JUST_NIL();
                    if (get_metamethod(vm, v, "__len", &mm)) {
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 1, &v, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        just_vm_push(vm, res);
                    } else {
                        // Count contiguous 0-based array elements: 0, 1, 2, ...
                        JustObjTable* tbl = JUST_AS_TABLE(v);
                        double n = 0.0;
                        JustValue dummy = JUST_NIL();
                        while (just_table_rawget(tbl, JUST_NUMBER(n), &dummy)) {
                            n += 1.0;
                        }
                        just_vm_push(vm, JUST_NUMBER(n));
                    }
                } else {
                    JustObjString* tv = just_vm_typeof(vm, v);
                    just_vm_runtime_error(vm, "Attempt to get length of %s.", tv->chars);
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                break;
            }
            case OP_CONCAT: {
                if (!concat_values(vm)) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                break;
            }

            case OP_BAND: BINARY_BIT_OP(&, "__band", "bitwise-and"); break;
            case OP_BOR:  BINARY_BIT_OP(|, "__bor", "bitwise-or"); break;
            case OP_BXOR: BINARY_BIT_OP(^, "__bxor", "bitwise-xor"); break;
            case OP_BNOT: {
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a)) {
                    int64_t ia = (int64_t)JUST_AS_NUMBER(a);
                    just_vm_push(vm, JUST_NUMBER((double)(~ia)));
                } else {
                    JustValue mm = JUST_NIL();
                    if (get_metamethod(vm, a, "__bnot", &mm)) {
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 1, &a, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        just_vm_push(vm, res);
                    } else {
                        JustObjString* ta = just_vm_typeof(vm, a);
                        just_vm_runtime_error(vm, "Cannot bitwise-not %s.", ta->chars);
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                }
                break;
            }
            case OP_SHL: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    int64_t shift = (int64_t)JUST_AS_NUMBER(b);
                    uint64_t ua = (uint64_t)(int64_t)JUST_AS_NUMBER(a);
                    uint64_t res = (shift < 0 || shift >= 64) ? 0u : (ua << (unsigned)shift);
                    just_vm_push(vm, JUST_NUMBER((double)(int64_t)res));
                } else {
                    if (!try_binary_mm(vm, a, b, "__shl", "shift-left")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_SHR: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    int64_t shift = (int64_t)JUST_AS_NUMBER(b);
                    int64_t ia = (int64_t)JUST_AS_NUMBER(a);
                    int64_t res = (shift < 0 || shift >= 64) ? (ia < 0 ? -1 : 0) : (ia >> (unsigned)shift);
                    just_vm_push(vm, JUST_NUMBER((double)res));
                } else {
                    if (!try_binary_mm(vm, a, b, "__shr", "shift-right")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }

            case OP_EQUAL:
            case OP_NOT_EQUAL: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                bool eq = just_values_equal(a, b);
                if (!eq && JUST_IS_TABLE(a) && JUST_IS_TABLE(b)) {
                    JustValue mm = JUST_NIL();
                    if (get_binary_metamethod(vm, a, b, "__eq", &mm)) {
                        JustValue args[2] = { a, b };
                        JustValue res = JUST_NIL();
                        if (!just_vm_call_sync(vm, mm, 2, args, &res)) {
                            return JUST_INTERPRET_RUNTIME_ERROR;
                        }
                        frame = &t->frames[t->frame_count - 1];
                        eq = !just_value_is_falsy(res);
                    }
                }
                just_vm_push(vm, JUST_BOOL(instruction == OP_EQUAL ? eq : !eq));
                break;
            }
            case OP_LESS: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) < JUST_AS_NUMBER(b)));
                } else {
                    if (!try_binary_mm(vm, a, b, "__lt", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_LESS_EQUAL: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) <= JUST_AS_NUMBER(b)));
                } else {
                    if (!try_binary_mm(vm, a, b, "__le", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_GREATER: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) > JUST_AS_NUMBER(b)));
                } else {
                    // a > b  <=>  b < a (__lt)
                    if (!try_binary_mm(vm, b, a, "__lt", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }
            case OP_GREATER_EQUAL: {
                JustValue b = stack_pop(t);
                JustValue a = stack_pop(t);
                if (JUST_IS_NUMBER(a) && JUST_IS_NUMBER(b)) {
                    just_vm_push(vm, JUST_BOOL(JUST_AS_NUMBER(a) >= JUST_AS_NUMBER(b)));
                } else {
                    // a >= b  <=>  b <= a (__le)
                    if (!try_binary_mm(vm, b, a, "__le", "compare")) {
                        return JUST_INTERPRET_RUNTIME_ERROR;
                    }
                    frame = &t->frames[t->frame_count - 1];
                }
                break;
            }

            case OP_JUMP: {
                uint16_t offset = READ_SHORT();
                frame->ip += offset;
                break;
            }
            case OP_JUMP_IF_FALSE: {
                uint16_t offset = READ_SHORT();
                if (just_value_is_falsy(stack_peek(t, 0))) {
                    frame->ip += offset;
                }
                break;
            }
            case OP_JUMP_IF_TRUE: {
                uint16_t offset = READ_SHORT();
                if (!just_value_is_falsy(stack_peek(t, 0))) {
                    frame->ip += offset;
                }
                break;
            }
            case OP_LOOP: {
                uint16_t offset = READ_SHORT();
                frame->ip -= offset;
                break;
            }

            case OP_CLOSURE: {
                JustObjFunction* fn = JUST_AS_FUNCTION(READ_CONSTANT());
                JustObjClosure* closure = just_closure_new(&vm->heap, fn);
                closure->module_env = frame->closure->module_env;
                closure->module_exports = frame->closure->module_exports;
                closure->module_dir = frame->closure->module_dir;
                just_vm_push(vm, JUST_OBJ(closure));
                for (uint16_t i = 0; i < closure->upvalue_count; i++) {
                    uint8_t is_local = READ_BYTE();
                    uint8_t index = READ_BYTE();
                    if (is_local) {
                        closure->upvalues[i] = capture_upvalue(vm, frame->slots + index);
                    } else {
                        closure->upvalues[i] = frame->closure->upvalues[index];
                    }
                }
                break;
            }
            case OP_CLOSE_UPVALUE: {
                close_upvalues(t, t->stack_top - 1);
                (void)stack_pop(t);
                break;
            }
            case OP_CALL: {
                uint8_t arg_count = READ_BYTE();
                uint8_t expected = READ_BYTE();
                if (!call_value_depth(vm, stack_peek(t, arg_count), arg_count, expected, 0)) {
                    return JUST_INTERPRET_RUNTIME_ERROR;
                }
                frame = &t->frames[t->frame_count - 1];
                break;
            }
            case OP_RETURN: {
                uint8_t ret_count = READ_BYTE();
                JustValue* ret_base = t->stack_top - ret_count;

                close_upvalues(t, frame->slots);

                uint8_t expected = frame->expected_results;
                JustValue* frame_slots = frame->slots;
                t->frame_count--;

                if (t->frame_count == 0) {
                    JustValue final_val = (ret_count > 0) ? ret_base[0] : JUST_NIL();
                    t->stack_top = t->stack;
                    if (out_result != nullptr) {
                        *out_result = final_val;
                    }
                    return JUST_INTERPRET_OK;
                }

                JustValue temp[32];
                uint8_t copy_n = ret_count < expected ? ret_count : expected;
                if (copy_n > 32) copy_n = 32;
                for (uint8_t i = 0; i < copy_n; i++) {
                    temp[i] = ret_base[i];
                }

                t->stack_top = frame_slots;
                for (uint8_t i = 0; i < expected; i++) {
                    just_vm_push(vm, i < copy_n ? temp[i] : JUST_NIL());
                }

                if (t->frame_count == stop_frame_count) {
                    return JUST_INTERPRET_OK;
                }

                frame = &t->frames[t->frame_count - 1];
                break;
            }
        }
    }

#undef READ_BYTE
#undef READ_SHORT
#undef READ_CONSTANT
#undef READ_STRING
#undef BINARY_NUM_OP
#undef BINARY_BIT_OP
}

JustInterpretResult just_vm_interpret(
    JustVM* vm,
    const char* source,
    JustValue* out_result
) {
    vm->error_message[0] = '\0';

    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(source, &arena, &program);
    if (parse_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", parse_res.error_message);
        just_arena_free(&arena);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    JustObjFunction* script_fn = nullptr;
    JustCompileResult comp_res = just_compile_program(&vm->heap, &program, &script_fn);
    just_arena_free(&arena);

    if (comp_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", comp_res.error_message);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    vm->heap.gc_suppress_depth++;
    JustObjClosure* script_closure = just_closure_new(&vm->heap, script_fn);
    script_closure->module_env = vm->module_env;
    script_closure->module_exports = vm->module_exports;
    script_closure->module_dir = vm->project_root;
    vm->current_thread->stack_top = vm->current_thread->stack;
    vm->current_thread->frame_count = 0;
    vm->current_thread->open_upvalues = nullptr;
    vm->temp_root_count = 0;

    just_vm_push(vm, JUST_OBJ(script_closure));
    bool ok = call_closure(vm, script_closure, 0, 1);
    vm->heap.gc_suppress_depth--;
    if (!ok) {
        return JUST_INTERPRET_RUNTIME_ERROR;
    }

    return vm_run_until(vm, 0, out_result);
}

bool just_vm_run_module_source(
    JustVM* vm,
    const char* source,
    const char* module_dir,
    JustValue* out_export
) {
    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(source, &arena, &program);
    if (parse_res.had_error) {
        just_vm_runtime_error(vm, "%s", parse_res.error_message);
        just_arena_free(&arena);
        return false;
    }

    JustObjFunction* mod_fn = nullptr;
    JustCompileResult comp_res = just_compile_program(&vm->heap, &program, &mod_fn);
    just_arena_free(&arena);

    if (comp_res.had_error) {
        just_vm_runtime_error(vm, "%s", comp_res.error_message);
        return false;
    }

    vm->heap.gc_suppress_depth++;
    JustObjTable* mod_env = just_table_new(&vm->heap);
    JustObjTable* mod_exports = just_table_new(&vm->heap);
    JustObjString* mod_dir_str = just_string_from_cstr(&vm->heap, module_dir != nullptr ? module_dir : ".");
    JustObjClosure* mod_closure = just_closure_new(&vm->heap, mod_fn);
    mod_closure->module_env = mod_env;
    mod_closure->module_exports = mod_exports;
    mod_closure->module_dir = mod_dir_str;
    just_vm_gc_push_root(vm, JUST_OBJ(mod_exports));
    vm->heap.gc_suppress_depth--;

    JustValue explicit_ret = JUST_NIL();
    bool ok = just_vm_call_sync(vm, JUST_OBJ(mod_closure), 0, nullptr, &explicit_ret);
    just_vm_gc_pop_roots(vm, 1);
    if (!ok) {
        return false;
    }

    // Explicit top-level `return value` overrides auto-exports (Lua style),
    // otherwise return the collected `public` exports table.
    *out_export = !JUST_IS_NIL(explicit_ret) ? explicit_ret : JUST_OBJ(mod_exports);
    return true;
}

JustInterpretResult just_vm_interpret_file(
    JustVM* vm,
    const char* file_path,
    JustValue* out_result
) {
    FILE* f = fopen(file_path, "rb");
    if (f == nullptr) {
        snprintf(vm->error_message, sizeof(vm->error_message), "Cannot open file '%s'.", file_path);
        return JUST_INTERPRET_RUNTIME_ERROR;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < 0) {
        fclose(f);
        snprintf(vm->error_message, sizeof(vm->error_message), "Failed to read file '%s'.", file_path);
        return JUST_INTERPRET_RUNTIME_ERROR;
    }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (buf == nullptr) {
        fclose(f);
        return JUST_INTERPRET_RUNTIME_ERROR;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    buf[n] = '\0';
    fclose(f);

    // Derive file directory for relative require() from this entry file.
    const char* slash = strrchr(file_path, '/');
    char dir_buf[512];
    if (slash == nullptr) {
        snprintf(dir_buf, sizeof(dir_buf), ".");
    } else {
        size_t dlen = (size_t)(slash - file_path);
        if (dlen == 0) {
            snprintf(dir_buf, sizeof(dir_buf), "/");
        } else {
            if (dlen >= sizeof(dir_buf)) dlen = sizeof(dir_buf) - 1;
            memcpy(dir_buf, file_path, dlen);
            dir_buf[dlen] = '\0';
        }
    }

    vm->error_message[0] = '\0';
    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(buf, &arena, &program);
    if (parse_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", parse_res.error_message);
        just_arena_free(&arena);
        free(buf);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    JustObjFunction* script_fn = nullptr;
    JustCompileResult comp_res = just_compile_program(&vm->heap, &program, &script_fn);
    just_arena_free(&arena);
    free(buf);

    if (comp_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", comp_res.error_message);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    vm->heap.gc_suppress_depth++;
    JustObjClosure* script_closure = just_closure_new(&vm->heap, script_fn);
    script_closure->module_env = vm->module_env;
    script_closure->module_exports = vm->module_exports;
    script_closure->module_dir = just_string_from_cstr(&vm->heap, dir_buf);
    vm->current_thread->stack_top = vm->current_thread->stack;
    vm->current_thread->frame_count = 0;
    vm->current_thread->open_upvalues = nullptr;
    vm->temp_root_count = 0;

    just_vm_push(vm, JUST_OBJ(script_closure));
    bool ok = call_closure(vm, script_closure, 0, 1);
    vm->heap.gc_suppress_depth--;
    if (!ok) {
        return JUST_INTERPRET_RUNTIME_ERROR;
    }

    return vm_run_until(vm, 0, out_result);
}
