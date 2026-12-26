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

    // 2. Host-registered native modules (`just_register_module`) or cached virtual modules
    {
        JustObjString* direct_key = just_string_from_cstr(&vm->heap, specifier);
        JustValue direct_cached = JUST_NIL();
        if (just_table_rawget(vm->modules, JUST_OBJ(direct_key), &direct_cached)) {
            if (JUST_IS_TABLE(direct_cached) && JUST_AS_TABLE(direct_cached) == vm->loading_sentinel) {
                just_vm_runtime_error(vm, "Circular require detected for '%s'.", specifier);
                return false;
            }
            *out_export = direct_cached;
            return true;
        }
    }

    // 3. Host virtual filesystem callback (`on_require`)
    if (vm->on_require != nullptr) {
        JustObjString* cache_key = just_string_from_cstr(&vm->heap, specifier);
        just_vm_gc_push_root(vm, JUST_OBJ(cache_key));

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

        char* custom_source = nullptr;
        if (vm->on_require(vm->host_userdata, specifier, &custom_source)) {
            if (custom_source == nullptr) {
                just_vm_gc_pop_roots(vm, 1);
                just_vm_runtime_error(vm, "on_require returned null source for '%s'.", specifier);
                return false;
            }
            (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), JUST_OBJ(vm->loading_sentinel));
            JustValue exported = JUST_NIL();
            bool ok = just_vm_run_module_source(vm, custom_source, specifier, ".", &exported);
            free(custom_source);
            if (!ok) {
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
        just_vm_gc_pop_roots(vm, 1);
    }

    // 3. Filesystem capability check
    if (!vm->allow_require_fs) {
        just_vm_runtime_error(vm, "require('%s'): filesystem access is disabled in sandbox mode.", specifier);
        return false;
    }

    // 4. Resolve filesystem path (`self/...`, `./...`, `../...`, or bare package)
    char candidate[PATH_MAX];
    if (!just_require_resolve_path(vm, specifier, candidate, sizeof(candidate))) {
        return false;
    }

    char canonical[PATH_MAX];
    const char* cache_path = just_path_canonicalize(candidate, canonical, sizeof(canonical));

    // 5. Path traversal jail: canonical path MUST stay inside canonical(project_root)
    if (vm->enforce_path_jail) {
        const char* root = (vm->project_root != nullptr) ? vm->project_root->chars : ".";
        char canon_root_buf[PATH_MAX];
        const char* canon_root = just_path_canonicalize(root, canon_root_buf, sizeof(canon_root_buf));
        size_t rlen = strlen(canon_root);
        bool inside = (strncmp(cache_path, canon_root, rlen) == 0) &&
                      (cache_path[rlen] == '/' || cache_path[rlen] == '\0' || (rlen == 1 && canon_root[0] == '/'));
        if (!inside) {
            just_vm_runtime_error(
                vm,
                "require('%s'): path escapes sandbox project_root.",
                specifier
            );
            return false;
        }
    }

    JustObjString* cache_key = just_string_from_cstr(&vm->heap, cache_path);
    just_vm_gc_push_root(vm, JUST_OBJ(cache_key));

    // 6. Check module cache & circular require guard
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

    // 7. Read and execute module source in isolated module environment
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
    bool ok = just_vm_run_module_source(vm, source, candidate, mod_dir, &exported);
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
