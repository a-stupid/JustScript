#ifndef JUST_REQUIRE_RESOLVER_H
#define JUST_REQUIRE_RESOLVER_H

#include "vm.h"

// Resolves a standard library module (`std/...`), using vm->modules cache.
[[nodiscard]] bool just_require_load_std(JustVM* vm, const char* subname, JustValue* out_export);

// Resolves a filesystem module specifier (`self/...`, `./...`, `../...`, or bare package)
// into a file path written to `out_path`.
[[nodiscard]] bool just_require_resolve_path(
    JustVM* vm,
    const char* specifier,
    char* out_path,
    size_t out_size
);

#endif // JUST_REQUIRE_RESOLVER_H
