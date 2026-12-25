#ifndef JUST_GC_H
#define JUST_GC_H

#include "common.h"
#include "memory.h"
#include "table.h"
#include "value.h"

typedef struct JustVM JustVM;

void just_gc_mark_object(JustHeap* heap, JustObj* obj);
void just_gc_mark_value(JustHeap* heap, JustValue value);
void just_gc_mark_table_map(JustHeap* heap, JustTableMap* map);

// Full Tri-color Mark-and-Sweep cycle (with weak string pool cleanup & __gc finalizers).
void just_gc_collect(JustVM* vm);

#endif // JUST_GC_H
