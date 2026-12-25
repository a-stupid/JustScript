#ifndef JUST_STDLIB_H
#define JUST_STDLIB_H

#include "common.h"
#include "vm.h"

[[nodiscard]] bool just_stdlib_require(
    JustVM* vm,
    const char* specifier,
    JustValue* out_export
);

#endif // JUST_STDLIB_H
