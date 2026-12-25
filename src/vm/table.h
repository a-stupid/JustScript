#ifndef JUST_TABLE_H
#define JUST_TABLE_H

#include "common.h"
#include "value.h"

typedef struct JustObjString JustObjString;

typedef struct {
    JustValue key;   // JUST_VAL_NIL => empty (value is nil) or tombstone (value is true)
    JustValue value;
} JustTableEntry;

typedef struct {
    size_t count;      // occupied + tombstones
    size_t live_count; // occupied only
    size_t capacity;   // always 0 or power of 2
    JustTableEntry* entries;
} JustTableMap;

void just_table_map_init(JustTableMap* map);
void just_table_map_free(JustHeap* heap, JustTableMap* map);

[[nodiscard]] bool just_table_map_get(const JustTableMap* map, JustValue key, JustValue* out_value);
bool just_table_map_set(JustHeap* heap, JustTableMap* map, JustValue key, JustValue value);
bool just_table_map_set_keep_nil(JustHeap* heap, JustTableMap* map, JustValue key, JustValue value);
bool just_table_map_delete(JustTableMap* map, JustValue key);
void just_table_map_clear(JustTableMap* map);

// Fast lookup for string interning without allocating a temporary ObjString.
[[nodiscard]] JustObjString* just_table_map_find_string(
    const JustTableMap* map,
    const char* chars,
    size_t length,
    uint32_t hash
);

// Removes unmarked ObjString keys (used by Tracing GC for the weak interning pool).
void just_table_map_remove_white(JustTableMap* map);

#endif // JUST_TABLE_H
