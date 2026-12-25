#include "arena.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t align_up(size_t value, size_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

static JustArenaBlock* arena_new_block(size_t capacity) {
    JustArenaBlock* block = (JustArenaBlock*)malloc(sizeof(JustArenaBlock) + capacity);
    if (block == nullptr) {
        fprintf(stderr, "JustScript fatal: arena out of memory (requested %zu bytes)\n", capacity);
        exit(EXIT_FAILURE);
    }
    block->next = nullptr;
    block->capacity = capacity;
    block->used = 0;
    return block;
}

void just_arena_init(JustArena* arena, size_t default_block_size) {
    arena->head = nullptr;
    arena->default_block_size = default_block_size > 0 ? default_block_size : 4096;
}

void just_arena_free(JustArena* arena) {
    JustArenaBlock* block = arena->head;
    while (block != nullptr) {
        JustArenaBlock* next = block->next;
        free(block);
        block = next;
    }
    arena->head = nullptr;
}

void* just_arena_alloc(JustArena* arena, size_t size) {
    size_t aligned = align_up(size == 0 ? 1 : size, alignof(max_align_t));
    if (arena->head == nullptr || arena->head->used + aligned > arena->head->capacity) {
        size_t cap = arena->default_block_size;
        if (aligned > cap) {
            cap = aligned;
        }
        JustArenaBlock* block = arena_new_block(cap);
        block->next = arena->head;
        arena->head = block;
    }

    void* ptr = arena->head->data + arena->head->used;
    arena->head->used += aligned;
    memset(ptr, 0, size);
    return ptr;
}
