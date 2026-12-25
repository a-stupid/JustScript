#include "gc.h"

#include <stdio.h>
#include <stdlib.h>

#include "object.h"
#include "vm.h"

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
            fprintf(stderr, "JustScript fatal: GC gray stack out of memory.\n");
            exit(EXIT_FAILURE);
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

static void blacken_object(JustHeap* heap, JustObj* obj) {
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
            just_gc_mark_table_map(heap, &table->entries);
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
    }
}

static void trace_references(JustHeap* heap) {
    while (heap->gray_count > 0) {
        JustObj* obj = heap->gray_stack[--heap->gray_count];
        blacken_object(heap, obj);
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
    just_gc_mark_value(heap, vm->error_value);

    for (size_t i = 0; i < vm->temp_root_count; i++) {
        just_gc_mark_value(heap, vm->temp_roots[i]);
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

    // 2. Trace transitive references (Tri-color gray -> black).
    trace_references(heap);

    // 3. Collect unreachable tables with `__gc` finalizers (Lua-style safe finalization).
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
        trace_references(heap);
    }

    // 4. Remove white strings from the weak interning table BEFORE sweeping.
    just_table_map_remove_white(&heap->strings);

    // 5. Sweep all remaining unmarked objects.
    sweep(heap);

    // 6. Update dynamic GC threshold.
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

    // 7. Run `__gc(self)` finalizers with GC suppressed (on the next cycle, gc_finalized==true -> swept).
    for (size_t i = 0; i < pending_count; i++) {
        JustValue arg = JUST_OBJ(pending[i].table);
        (void)just_vm_call_sync(vm, pending[i].finalizer, 1, &arg, nullptr);
    }
    free(pending);

    heap->gc_suppress_depth--;
}
