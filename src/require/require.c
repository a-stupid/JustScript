#define _POSIX_C_SOURCE 200809L

#include "require.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "path_utils.h"
#include "resolver.h"

bool just_require(JustVM* vm, const char* specifier, JustValue* out_export) {
    // 1. Standard library: `std/...`
    if (strncmp(specifier, "std/", 4) == 0) {
        return just_require_load_std(vm, specifier, out_export);
    }

    // 2. Resolve filesystem path (`self/...`, `./...`, `../...`, or bare package)
    char candidate[PATH_MAX];
    if (!just_require_resolve_path(vm, specifier, candidate, sizeof(candidate))) {
        return false;
    }

    char canonical[PATH_MAX];
    const char* cache_path = just_path_canonicalize(candidate, canonical, sizeof(canonical));

    JustObjString* cache_key = just_string_from_cstr(&vm->heap, cache_path);
    just_vm_gc_push_root(vm, JUST_OBJ(cache_key));

    // 3. Check module cache & circular require guard
    JustValue cached = JUST_NIL();
    if (just_table_rawget(vm->modules, JUST_OBJ(cache_key), &cached)) {
        just_vm_gc_pop_roots(vm, 1);
        if (JUST_IS_TABLE(cached) && JUST_AS_TABLE(cached) == vm->loading_sentinel) {
            just_vm_runtime_error(vm, "Circular require detected for '%s'.", specifier);
            return false;
        }
        *out_export = cached;
        return true;
    }

    // Mark as currently loading for circular require detection.
    (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), JUST_OBJ(vm->loading_sentinel));

    // 4. Read and execute module source in isolated module environment
    char* source = just_path_read_file_cstr(cache_path, nullptr);
    if (source == nullptr) {
        (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), JUST_NIL());
        just_vm_gc_pop_roots(vm, 1);
        just_vm_runtime_error(vm, "Failed to read module '%s'.", cache_path);
        return false;
    }

    char mod_dir[PATH_MAX];
    just_path_extract_dirname(cache_path, mod_dir, sizeof(mod_dir));

    JustValue exported = JUST_NIL();
    bool ok = just_vm_run_module_source(vm, source, mod_dir, &exported);
    free(source);

    if (!ok) {
        // Clear loading sentinel on failure so subsequent requires don't see a stale cycle.
        (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), JUST_NIL());
        just_vm_gc_pop_roots(vm, 1);
        return false;
    }

    vm->heap.gc_suppress_depth++;
    (void)just_table_map_set_keep_nil(&vm->heap, &vm->modules->entries, JUST_OBJ(cache_key), exported);
    vm->heap.gc_suppress_depth--;
    just_vm_gc_pop_roots(vm, 1);
    *out_export = exported;
    return true;
}
