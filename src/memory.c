#include "memory.h"

#include <stdio.h>
#include <stdlib.h>

#include "object.h"

void just_heap_init(JustHeap* heap) {
    heap->objects = nullptr;
    just_table_map_init(&heap->strings);
    heap->bytes_allocated = 0;
    heap->next_gc = JUST_GC_INITIAL_THRESHOLD;
    heap->gray_stack = nullptr;
    heap->gray_count = 0;
    heap->gray_capacity = 0;
    heap->on_gc = nullptr;
    heap->gc_userdata = nullptr;
    heap->gc_suppress_depth = 0;
    heap->gc_collections = 0;
}

void just_heap_free(JustHeap* heap) {
    heap->gc_suppress_depth++;
    JustObj* obj = heap->objects;
    while (obj != nullptr) {
        JustObj* next = obj->next;
        just_obj_free(heap, obj);
        obj = next;
    }
    heap->objects = nullptr;

    just_table_map_free(heap, &heap->strings);
    free(heap->gray_stack);
    heap->gray_stack = nullptr;
    heap->gray_count = 0;
    heap->gray_capacity = 0;
    heap->gc_suppress_depth--;
}

void* just_reallocate(JustHeap* heap, void* pointer, size_t old_size, size_t new_size) {
    if (heap != nullptr) {
        if (new_size > old_size) {
            heap->bytes_allocated += (new_size - old_size);
        } else {
            heap->bytes_allocated -= (old_size - new_size);
        }

        if (new_size > old_size && heap->gc_suppress_depth == 0 && heap->on_gc != nullptr) {
#ifdef JUST_DEBUG_STRESS_GC
            heap->on_gc(heap, heap->gc_userdata);
#else
            if (heap->bytes_allocated > heap->next_gc) {
                heap->on_gc(heap, heap->gc_userdata);
            }
#endif
        }
    }

    if (new_size == 0) {
        free(pointer);
        return nullptr;
    }

    void* result = realloc(pointer, new_size);
    if (result == nullptr) {
        fprintf(stderr, "JustScript fatal: out of memory (requested %zu bytes)\n", new_size);
        exit(EXIT_FAILURE);
    }
    return result;
}
