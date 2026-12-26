#ifndef JUST_MEMORY_H
#define JUST_MEMORY_H

#include "common.h"
#include "table.h"

typedef struct JustObj JustObj;

typedef void (*JustGcCallback)(JustHeap* heap, void* userdata);

struct JustHeap {
    JustObj* objects;
    JustTableMap strings; // Weak interning table for ObjString
    size_t bytes_allocated;
    size_t next_gc;

    // Tri-color GC worklist (used in Milestone 5)
    JustObj** gray_stack;
    size_t gray_count;
    size_t gray_capacity;

    JustGcCallback on_gc;
    void* gc_userdata;
    int gc_suppress_depth;
    size_t gc_collections;

    // Sandbox memory cap (0 = unlimited)
    size_t max_memory_bytes;
    bool oom_triggered;
};

void just_heap_init(JustHeap* heap);
void just_heap_free(JustHeap* heap);

[[nodiscard]] void* just_reallocate(JustHeap* heap, void* pointer, size_t old_size, size_t new_size);

#define JUST_ALLOCATE(heap, type, count) \
    ((type*)just_reallocate((heap), nullptr, 0, sizeof(type) * (count)))

#define JUST_FREE(heap, type, pointer) \
    ((void)just_reallocate((heap), (pointer), sizeof(type), 0))

#define JUST_GROW_CAPACITY(capacity) \
    ((capacity) < 8 ? 8 : (capacity) * 2)

#define JUST_GROW_ARRAY(heap, type, pointer, old_count, new_count) \
    ((type*)just_reallocate((heap), (pointer), sizeof(type) * (old_count), sizeof(type) * (new_count)))

#define JUST_FREE_ARRAY(heap, type, pointer, old_count) \
    ((void)just_reallocate((heap), (pointer), sizeof(type) * (old_count), 0))

#endif // JUST_MEMORY_H
