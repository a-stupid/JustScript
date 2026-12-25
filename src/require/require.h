#ifndef JUST_REQUIRE_H
#define JUST_REQUIRE_H

#include "vm.h"

// Resolves and loads `std/...`, `self/...`, `./...`, `../...`, and bare packages.
// Returns true and writes exported value into `*out_export`, or raises a VM error and returns false.
[[nodiscard]] bool just_require(JustVM* vm, const char* specifier, JustValue* out_export);

#endif // JUST_REQUIRE_H
