#include "table.h"

#include <math.h>
#include <string.h>

#include "memory.h"
#include "object.h"

static const double JUST_TABLE_MAX_LOAD = 0.75;

static bool is_valid_key(JustValue key) {
    if (JUST_IS_NIL(key)) {
        return false;
    }
    if (JUST_IS_NUMBER(key) && isnan(JUST_AS_NUMBER(key))) {
        return false;
    }
    return true;
}

void just_table_map_init(JustTableMap* map) {
    map->count = 0;
    map->live_count = 0;
    map->capacity = 0;
    map->entries = nullptr;
}

void just_table_map_free(JustHeap* heap, JustTableMap* map) {
    JUST_FREE_ARRAY(heap, JustTableEntry, map->entries, map->capacity);
    just_table_map_init(map);
}

static JustTableEntry* find_entry(JustTableEntry* entries, size_t capacity, JustValue key) {
    size_t mask = capacity - 1;
    size_t index = (size_t)just_value_hash(key) & mask;
    JustTableEntry* tombstone = nullptr;

    for (;;) {
        JustTableEntry* entry = &entries[index];
        if (JUST_IS_NIL(entry->key)) {
            if (JUST_IS_NIL(entry->value)) {
                // Empty slot.
                return tombstone != nullptr ? tombstone : entry;
            } else {
                // Tombstone.
                if (tombstone == nullptr) {
                    tombstone = entry;
                }
            }
        } else if (just_values_equal(entry->key, key)) {
            return entry;
        }
        index = (index + 1) & mask;
    }
}

static void adjust_capacity(JustHeap* heap, JustTableMap* map, size_t new_capacity) {
    JustTableEntry* entries = JUST_ALLOCATE(heap, JustTableEntry, new_capacity);
    for (size_t i = 0; i < new_capacity; i++) {
        entries[i].key = JUST_NIL();
        entries[i].value = JUST_NIL();
    }

    map->count = 0;
    map->live_count = 0;
    for (size_t i = 0; i < map->capacity; i++) {
        JustTableEntry* entry = &map->entries[i];
        if (JUST_IS_NIL(entry->key)) {
            continue;
        }
        JustTableEntry* dest = find_entry(entries, new_capacity, entry->key);
        dest->key = entry->key;
        dest->value = entry->value;
        map->count++;
        map->live_count++;
    }

    JUST_FREE_ARRAY(heap, JustTableEntry, map->entries, map->capacity);
    map->entries = entries;
    map->capacity = new_capacity;
}

bool just_table_map_get(const JustTableMap* map, JustValue key, JustValue* out_value) {
    if (map->live_count == 0 || !is_valid_key(key)) {
        return false;
    }

    JustTableEntry* entry = find_entry(map->entries, map->capacity, key);
    if (JUST_IS_NIL(entry->key)) {
        return false;
    }

    if (out_value != nullptr) {
        *out_value = entry->value;
    }
    return true;
}

static bool table_map_set_internal(
    JustHeap* heap,
    JustTableMap* map,
    JustValue key,
    JustValue value,
    bool delete_on_nil
) {
    if (!is_valid_key(key)) {
        return false;
    }

    if (delete_on_nil && JUST_IS_NIL(value)) {
        (void)just_table_map_delete(map, key);
        return false;
    }

    if ((double)(map->count + 1) > (double)map->capacity * JUST_TABLE_MAX_LOAD) {
        size_t new_capacity = JUST_GROW_CAPACITY(map->capacity);
        adjust_capacity(heap, map, new_capacity);
    }

    JustTableEntry* entry = find_entry(map->entries, map->capacity, key);
    bool is_new_key = JUST_IS_NIL(entry->key);
    if (is_new_key) {
        if (JUST_IS_NIL(entry->value)) {
            map->count++;
        }
        map->live_count++;
    }

    entry->key = key;
    entry->value = value;
    return is_new_key;
}

bool just_table_map_set(JustHeap* heap, JustTableMap* map, JustValue key, JustValue value) {
    return table_map_set_internal(heap, map, key, value, true);
}

bool just_table_map_set_keep_nil(JustHeap* heap, JustTableMap* map, JustValue key, JustValue value) {
    return table_map_set_internal(heap, map, key, value, false);
}

bool just_table_map_delete(JustTableMap* map, JustValue key) {
    if (map->live_count == 0 || !is_valid_key(key)) {
        return false;
    }

    JustTableEntry* entry = find_entry(map->entries, map->capacity, key);
    if (JUST_IS_NIL(entry->key)) {
        return false;
    }

    // Place a tombstone.
    entry->key = JUST_NIL();
    entry->value = JUST_BOOL(true);
    map->live_count--;
    return true;
}

JustObjString* just_table_map_find_string(
    const JustTableMap* map,
    const char* chars,
    size_t length,
    uint32_t hash
) {
    if (map->live_count == 0) {
        return nullptr;
    }

    size_t mask = map->capacity - 1;
    size_t index = (size_t)hash & mask;

    for (;;) {
        JustTableEntry* entry = &map->entries[index];
        if (JUST_IS_NIL(entry->key)) {
            if (JUST_IS_NIL(entry->value)) {
                return nullptr;
            }
        } else if (JUST_IS_OBJ(entry->key) && JUST_AS_OBJ(entry->key)->type == JUST_OBJ_STRING) {
            JustObjString* str = (JustObjString*)JUST_AS_OBJ(entry->key);
            if (str->length == length && str->hash == hash && memcmp(str->chars, chars, length) == 0) {
                return str;
            }
        }
        index = (index + 1) & mask;
    }
}

void just_table_map_clear(JustTableMap* map) {
    for (size_t i = 0; i < map->capacity; i++) {
        map->entries[i].key = JUST_NIL();
        map->entries[i].value = JUST_NIL();
    }
    map->count = 0;
    map->live_count = 0;
}

void just_table_map_remove_white(JustTableMap* map) {
    for (size_t i = 0; i < map->capacity; i++) {
        JustTableEntry* entry = &map->entries[i];
        if (JUST_IS_OBJ(entry->key) && !JUST_AS_OBJ(entry->key)->is_marked) {
            entry->key = JUST_NIL();
            entry->value = JUST_BOOL(true);
            map->live_count--;
        }
    }
}
