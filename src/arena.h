#ifndef JUST_ARENA_H
#define JUST_ARENA_H

#include "common.h"

typedef struct JustArenaBlock {
    struct JustArenaBlock* next;
    size_t capacity;
    size_t used;
    alignas(max_align_t) uint8_t data[];
} JustArenaBlock;

typedef struct {
    JustArenaBlock* head;
    size_t default_block_size;
} JustArena;

void just_arena_init(JustArena* arena, size_t default_block_size);
void just_arena_free(JustArena* arena);
[[nodiscard]] void* just_arena_alloc(JustArena* arena, size_t size);

#define JUST_ARENA_NEW(arena, type) \
    ((type*)just_arena_alloc((arena), sizeof(type)))

#endif // JUST_ARENA_H
