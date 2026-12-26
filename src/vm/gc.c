#include "gc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "object.h"
#include "vm.h"

static bool value_is_dead_obj(JustValue v) {
    return JUST_IS_OBJ(v) && !JUST_AS_OBJ(v)->is_marked;
}

static void table_get_weak_mode(
    const JustObjString* mode_key,
    const JustObjTable* table,
    bool* out_weak_k,
    bool* out_weak_v
) {
    *out_weak_k = false;
    *out_weak_v = false;
    if (mode_key == nullptr || table == nullptr || table->metatable == nullptr) {
        return;
    }
    JustValue mode_val = JUST_NIL();
    if (just_table_rawget(table->metatable, JUST_OBJ(mode_key), &mode_val) &&
        JUST_IS_STRING(mode_val)) {
        const char* s = JUST_AS_CSTRING(mode_val);
        *out_weak_k = (strchr(s, 'k') != nullptr);
        *out_weak_v = (strchr(s, 'v') != nullptr);
    }
}

void just_gc_mark_object(JustHeap* heap, JustObj* obj) {
    if (obj == nullptr || obj->is_marked) {
        return;
    }

#ifdef JUST_DEBUG_LOG_GC
    printf("[gc] mark %p ", (void*)obj);
    just_value_print(JUST_OBJ(obj));
    printf("\n");
#endif

    obj->is_marked = true;

    if (heap->gray_capacity < heap->gray_count + 1) {
        size_t new_cap = JUST_GROW_CAPACITY(heap->gray_capacity);
        JustObj** new_stack = (JustObj**)realloc(heap->gray_stack, sizeof(JustObj*) * new_cap);
        if (new_stack == nullptr) {
            heap->oom_triggered = true;
            return;
        }
        heap->gray_stack = new_stack;
        heap->gray_capacity = new_cap;
    }

    heap->gray_stack[heap->gray_count++] = obj;
}

void just_gc_mark_value(JustHeap* heap, JustValue value) {
    if (JUST_IS_OBJ(value)) {
        just_gc_mark_object(heap, JUST_AS_OBJ(value));
    }
}

void just_gc_mark_table_map(JustHeap* heap, JustTableMap* map) {
    for (size_t i = 0; i < map->capacity; i++) {
        JustTableEntry* entry = &map->entries[i];
        if (!JUST_IS_NIL(entry->key)) {
            just_gc_mark_value(heap, entry->key);
            just_gc_mark_value(heap, entry->value);
        }
    }
}

static void mark_value_array(JustHeap* heap, JustValueArray* array) {
    for (size_t i = 0; i < array->count; i++) {
        just_gc_mark_value(heap, array->values[i]);
    }
}

static void blacken_object(JustVM* vm, JustObj* obj) {
    JustHeap* heap = &vm->heap;
#ifdef JUST_DEBUG_LOG_GC
    printf("[gc] blacken %p ", (void*)obj);
    just_value_print(JUST_OBJ(obj));
    printf("\n");
#endif

    switch (obj->type) {
        case JUST_OBJ_STRING:
            break;

        case JUST_OBJ_NATIVE: {
            JustObjNative* native = (JustObjNative*)obj;
            just_gc_mark_object(heap, (JustObj*)native->name);
            break;
        }

        case JUST_OBJ_OVERLOAD: {
            JustObjOverload* ov = (JustObjOverload*)obj;
            just_gc_mark_object(heap, (JustObj*)ov->name);
            for (size_t i = 0; i < JUST_OVERLOAD_FAST_ARITY; i++) {
                just_gc_mark_object(heap, (JustObj*)ov->exact[i]);
            }
            for (size_t i = 0; i < ov->extra_count; i++) {
                just_gc_mark_object(heap, (JustObj*)ov->extra_exact[i]);
            }
            for (size_t i = 0; i < ov->variadic_count; i++) {
                just_gc_mark_object(heap, (JustObj*)ov->variadics[i]);
            }
            break;
        }

        case JUST_OBJ_UPVALUE: {
            JustObjUpvalue* uv = (JustObjUpvalue*)obj;
            just_gc_mark_value(heap, uv->closed);
            break;
        }

        case JUST_OBJ_FUNCTION: {
            JustObjFunction* fn = (JustObjFunction*)obj;
            just_gc_mark_object(heap, (JustObj*)fn->name);
            just_gc_mark_object(heap, (JustObj*)fn->source_name);
            if (fn->param_names != nullptr) {
                for (uint8_t i = 0; i < fn->arity; i++) {
                    just_gc_mark_object(heap, (JustObj*)fn->param_names[i]);
                }
            }
            mark_value_array(heap, &fn->chunk.constants);
            break;
        }

        case JUST_OBJ_CLOSURE: {
            JustObjClosure* closure = (JustObjClosure*)obj;
            just_gc_mark_object(heap, (JustObj*)closure->function);
            just_gc_mark_object(heap, (JustObj*)closure->module_env);
            just_gc_mark_object(heap, (JustObj*)closure->module_exports);
            just_gc_mark_object(heap, (JustObj*)closure->module_dir);
            for (uint16_t i = 0; i < closure->upvalue_count; i++) {
                just_gc_mark_object(heap, (JustObj*)closure->upvalues[i]);
            }
            break;
        }

        case JUST_OBJ_TABLE: {
            JustObjTable* table = (JustObjTable*)obj;
            // CRITICAL: Always trace metatable pointer!
            just_gc_mark_object(heap, (JustObj*)table->metatable);
            bool weak_k = false;
            bool weak_v = false;
            table_get_weak_mode(vm->mode_key_str, table, &weak_k, &weak_v);
            if (!weak_v) {
                // Integer keys in array[] are numbers (never collectible), so values are strong
                // unless values themselves are weak (`__mode` contains 'v').
                for (size_t i = 0; i < table->array_capacity; i++) {
                    if (!JUST_IS_NIL(table->array[i])) {
                        just_gc_mark_value(heap, table->array[i]);
                    }
                }
            }
            if (!weak_k && !weak_v) {
                just_gc_mark_table_map(heap, &table->entries);
            } else if (!weak_k && weak_v) {
                for (size_t i = 0; i < table->entries.capacity; i++) {
                    JustTableEntry* entry = &table->entries.entries[i];
                    if (!JUST_IS_NIL(entry->key)) {
                        just_gc_mark_value(heap, entry->key);
                    }
                }
            } else if (weak_k && !weak_v) {
                // Ephemeron: mark value only if key is already known alive.
                for (size_t i = 0; i < table->entries.capacity; i++) {
                    JustTableEntry* entry = &table->entries.entries[i];
                    if (!JUST_IS_NIL(entry->key) && !value_is_dead_obj(entry->key)) {
                        just_gc_mark_value(heap, entry->value);
                    }
                }
            }
            // If weak_k && weak_v ("kv"), mark neither key nor value.
            break;
        }

        case JUST_OBJ_THREAD: {
            JustObjThread* thread = (JustObjThread*)obj;
            just_gc_mark_value(heap, thread->entry_fn);
            for (uint8_t i = 0; i < thread->yield_count; i++) {
                just_gc_mark_value(heap, thread->yield_values[i]);
            }
            for (JustValue* slot = thread->stack; slot < thread->stack_top; slot++) {
                just_gc_mark_value(heap, *slot);
            }
            for (size_t i = 0; i < thread->frame_count; i++) {
                just_gc_mark_object(heap, (JustObj*)thread->frames[i].closure);
            }
            for (JustObjUpvalue* uv = thread->open_upvalues; uv != nullptr; uv = uv->next) {
                just_gc_mark_object(heap, (JustObj*)uv);
            }
            break;
        }

        case JUST_OBJ_USERDATA: {
            JustObjUserdata* ud = (JustObjUserdata*)obj;
            just_gc_mark_object(heap, (JustObj*)ud->metatable);
            break;
        }
    }
}

static void trace_references(JustVM* vm) {
    JustHeap* heap = &vm->heap;
    while (heap->gray_count > 0) {
        JustObj* obj = heap->gray_stack[--heap->gray_count];
        blacken_object(vm, obj);
    }
}

// Fixpoint propagation for ephemeron tables (`__mode = "k"`): if a key became marked,
// mark its associated value and trace newly reachable objects until convergence.
static void propagate_ephemerons(JustVM* vm) {
    JustHeap* heap = &vm->heap;
    bool changed = true;
    while (changed) {
        changed = false;
        for (JustObj* obj = heap->objects; obj != nullptr; obj = obj->next) {
            if (!obj->is_marked || obj->type != JUST_OBJ_TABLE) {
                continue;
            }
            JustObjTable* tbl = (JustObjTable*)obj;
            bool weak_k = false;
            bool weak_v = false;
            table_get_weak_mode(vm->mode_key_str, tbl, &weak_k, &weak_v);
            if (!weak_k || weak_v) {
                continue;
            }
            for (size_t i = 0; i < tbl->entries.capacity; i++) {
                JustTableEntry* entry = &tbl->entries.entries[i];
                if (!JUST_IS_NIL(entry->key) &&
                    !value_is_dead_obj(entry->key) &&
                    value_is_dead_obj(entry->value)) {
                    just_gc_mark_value(heap, entry->value);
                    changed = true;
                }
            }
        }
        if (changed) {
            trace_references(vm);
        }
    }
}

static void clear_weak_tables(JustVM* vm, bool clear_keys, bool clear_values) {
    JustHeap* heap = &vm->heap;
    for (JustObj* obj = heap->objects; obj != nullptr; obj = obj->next) {
        if (!obj->is_marked || obj->type != JUST_OBJ_TABLE) {
            continue;
        }
        JustObjTable* tbl = (JustObjTable*)obj;
        bool weak_k = false;
        bool weak_v = false;
        table_get_weak_mode(vm->mode_key_str, tbl, &weak_k, &weak_v);
        bool check_k = clear_keys && weak_k;
        bool check_v = clear_values && weak_v;
        if (!check_k && !check_v) {
            continue;
        }
        if (check_v) {
            for (size_t i = 0; i < tbl->array_capacity; i++) {
                if (!JUST_IS_NIL(tbl->array[i]) && value_is_dead_obj(tbl->array[i])) {
                    tbl->array[i] = JUST_NIL();
                    tbl->array_live--;
                }
            }
        }
        for (size_t i = 0; i < tbl->entries.capacity; i++) {
            JustTableEntry* entry = &tbl->entries.entries[i];
            if (JUST_IS_NIL(entry->key)) {
                continue;
            }
            bool dead_k = check_k && value_is_dead_obj(entry->key);
            bool dead_v = check_v && value_is_dead_obj(entry->value);
            if (dead_k || dead_v) {
                entry->key = JUST_NIL();
                entry->value = JUST_BOOL(true); // tombstone
                tbl->entries.live_count--;
            }
        }
    }
}

static void mark_vm_roots(JustVM* vm) {
    JustHeap* heap = &vm->heap;

    just_gc_mark_object(heap, (JustObj*)vm->main_thread);
    just_gc_mark_object(heap, (JustObj*)vm->current_thread);
    just_gc_mark_object(heap, (JustObj*)vm->builtins);
    just_gc_mark_object(heap, (JustObj*)vm->module_env);
    just_gc_mark_object(heap, (JustObj*)vm->module_exports);
    just_gc_mark_object(heap, (JustObj*)vm->modules);
    just_gc_mark_object(heap, (JustObj*)vm->loading_sentinel);
    just_gc_mark_object(heap, (JustObj*)vm->project_root);
    just_gc_mark_object(heap, (JustObj*)vm->pairs_mt);
    just_gc_mark_object(heap, (JustObj*)vm->ipairs_mt);
    just_gc_mark_object(heap, (JustObj*)vm->enum_mt);
    just_gc_mark_object(heap, (JustObj*)vm->string_mt);
    just_gc_mark_object(heap, (JustObj*)vm->number_mt);
    just_gc_mark_object(heap, (JustObj*)vm->cli_args);
    just_gc_mark_object(heap, (JustObj*)vm->coro_wrap_mt);
    just_gc_mark_object(heap, (JustObj*)vm->gc_key_str);
    just_gc_mark_object(heap, (JustObj*)vm->mode_key_str);
    for (int i = 0; i < JUST_MM_COUNT; i++) {
        just_gc_mark_object(heap, (JustObj*)vm->mm_keys[i]);
    }
    just_gc_mark_value(heap, vm->error_value);

    for (size_t i = 0; i < vm->temp_root_count; i++) {
        just_gc_mark_value(heap, vm->temp_roots[i]);
    }

    for (size_t i = 0; i < vm->userdata_type_count; i++) {
        just_gc_mark_object(heap, (JustObj*)vm->userdata_types[i].name);
        just_gc_mark_object(heap, (JustObj*)vm->userdata_types[i].metatable);
    }

    for (size_t i = 0; i < vm->ref_capacity; i++) {
        if (vm->refs[i].in_use) {
            just_gc_mark_value(heap, vm->refs[i].value);
        }
    }

    for (size_t i = 0; i < vm->ready_count; i++) {
        just_gc_mark_object(heap, (JustObj*)vm->ready_queue[i].thread);
        for (uint8_t j = 0; j < vm->ready_queue[i].arg_count; j++) {
            just_gc_mark_value(heap, vm->ready_queue[i].args[j]);
        }
    }

    for (size_t i = 0; i < vm->timer_count; i++) {
        just_gc_mark_object(heap, (JustObj*)vm->timer_queue[i].thread);
        for (uint8_t j = 0; j < vm->timer_queue[i].arg_count; j++) {
            just_gc_mark_value(heap, vm->timer_queue[i].args[j]);
        }
    }
}

static void sweep(JustHeap* heap) {
    JustObj* prev = nullptr;
    JustObj* obj = heap->objects;
    while (obj != nullptr) {
        if (obj->is_marked) {
            obj->is_marked = false;
            prev = obj;
            obj = obj->next;
        } else {
            JustObj* unreached = obj;
            obj = obj->next;
            if (prev != nullptr) {
                prev->next = obj;
            } else {
                heap->objects = obj;
            }

#ifdef JUST_DEBUG_LOG_GC
            printf("[gc] free %p\n", (void*)unreached);
#endif
            just_obj_free(heap, unreached);
        }
    }
}

void just_gc_collect(JustVM* vm) {
    JustHeap* heap = &vm->heap;
    if (heap->gc_suppress_depth > 0) {
        return;
    }

    heap->gc_suppress_depth++;
    heap->gc_collections++;

#ifdef JUST_DEBUG_LOG_GC
    size_t before = heap->bytes_allocated;
    printf("[gc] -- begin (bytes=%zu)\n", before);
#endif

    // 1. Mark all VM roots.
    mark_vm_roots(vm);

    // 2. Trace transitive references (Tri-color gray -> black) + ephemeron fixpoint.
    trace_references(vm);
    propagate_ephemerons(vm);

    // 3. Clear weak values BEFORE resurrecting tables for `__gc` finalizers.
    clear_weak_tables(vm, false, true);

    // 4. Collect unreachable tables with `__gc` finalizers (Lua-style safe finalization).
    typedef struct {
        JustObjTable* table;
        JustValue finalizer;
    } PendingFinalizer;

    PendingFinalizer* pending = nullptr;
    size_t pending_count = 0;
    size_t pending_cap = 0;

    if (vm->gc_key_str != nullptr) {
        for (JustObj* obj = heap->objects; obj != nullptr; obj = obj->next) {
            if (!obj->is_marked && obj->type == JUST_OBJ_TABLE) {
                JustObjTable* tbl = (JustObjTable*)obj;
                if (!tbl->gc_finalized && tbl->metatable != nullptr) {
                    JustValue mm = JUST_NIL();
                    if (just_table_rawget(tbl->metatable, JUST_OBJ(vm->gc_key_str), &mm)) {
                        tbl->gc_finalized = true;
                        if (pending_count == pending_cap) {
                            pending_cap = pending_cap < 8 ? 8 : pending_cap * 2;
                            pending = (PendingFinalizer*)realloc(pending, sizeof(PendingFinalizer) * pending_cap);
                        }
                        pending[pending_count++] = (PendingFinalizer){ .table = tbl, .finalizer = mm };
                    }
                }
            }
        }
    }

    // Keep finalized tables & their finalizer closures alive until `__gc` finishes.
    if (pending_count > 0) {
        for (size_t i = 0; i < pending_count; i++) {
            just_gc_mark_object(heap, (JustObj*)pending[i].table);
            just_gc_mark_value(heap, pending[i].finalizer);
        }
        trace_references(vm);
        propagate_ephemerons(vm);
    }

    // 5. Clear remaining weak keys/values and remove white strings from weak interning pool.
    clear_weak_tables(vm, true, true);
    just_table_map_remove_white(&heap->strings);

    // 6. Sweep all remaining unmarked objects.
    sweep(heap);

    // 7. Update dynamic GC threshold.
    size_t next = heap->bytes_allocated * JUST_GC_HEAP_GROW_FACTOR;
    if (next < 64 * 1024) {
        next = 64 * 1024;
    }
    heap->next_gc = next;

#ifdef JUST_DEBUG_LOG_GC
    printf("[gc] -- end (collected=%zu, remaining=%zu, next=%zu)\n",
           before > heap->bytes_allocated ? before - heap->bytes_allocated : 0,
           heap->bytes_allocated,
           heap->next_gc);
#endif

    // 8. Run `__gc(self)` finalizers with GC suppressed (on the next cycle, gc_finalized==true -> swept).
    for (size_t i = 0; i < pending_count; i++) {
        JustValue arg = JUST_OBJ(pending[i].table);
        (void)just_vm_call_sync(vm, pending[i].finalizer, 1, &arg, nullptr);
    }
    free(pending);

    heap->gc_suppress_depth--;
}
