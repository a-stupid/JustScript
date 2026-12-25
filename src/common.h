#ifndef JUST_COMMON_H
#define JUST_COMMON_H

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

// Modern C23 sanity check
#if !defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L
#error "JustScript requires a C23-compliant compiler (e.g. clang -std=c23)."
#endif

// Runtime tuning constants (C23 typed enums)
enum : size_t {
    JUST_GC_INITIAL_THRESHOLD = 1024 * 1024, // 1 MiB
    JUST_GC_HEAP_GROW_FACTOR  = 2,
};

enum : int {
    JUST_MAX_METATABLE_DEPTH = 100,
};

#endif // JUST_COMMON_H
