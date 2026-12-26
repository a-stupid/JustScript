#define _POSIX_C_SOURCE 200809L

#include "resolver.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "path_utils.h"
#include "stdlib_internal.h"

bool just_require_load_std(JustVM* vm, const char* subname, JustValue* out_export) {
    vm->heap.gc_suppress_depth++;
    JustObjString* cache_key = just_string_from_cstr(&vm->heap, subname);
    if (just_table_rawget(vm->modules, JUST_OBJ(cache_key), out_export)) {
        vm->heap.gc_suppress_depth--;
        return true;
    }

    JustObjTable* mod = nullptr;
    if (strcmp(subname, "std/math") == 0) {
        mod = just_build_std_math(vm);
    } else if (strcmp(subname, "std/string") == 0) {
        mod = just_build_std_string(vm);
    } else if (strcmp(subname, "std/table") == 0) {
        mod = just_build_std_table(vm);
    } else if (strcmp(subname, "std/io") == 0) {
        if (!vm->allow_io) {
            vm->heap.gc_suppress_depth--;
            just_vm_runtime_error(vm, "std/io is disabled in sandbox mode.");
            return false;
        }
        mod = just_build_std_io(vm);
    } else if (strcmp(subname, "std/os") == 0) {
        mod = just_build_std_os(vm);
    } else if (strcmp(subname, "std/json") == 0) {
        mod = just_build_std_json(vm);
    } else if (strcmp(subname, "std/coroutine") == 0) {
        mod = just_build_std_coroutine(vm);
    } else if (strcmp(subname, "std/task") == 0) {
        mod = just_build_std_task(vm);
    } else if (strcmp(subname, "std/debug") == 0) {
        mod = just_build_std_debug(vm);
    }

    if (mod == nullptr) {
        vm->heap.gc_suppress_depth--;
        just_vm_runtime_error(vm, "Unknown standard library '%s'.", subname);
        return false;
    }

    *out_export = JUST_OBJ(mod);
    (void)just_table_rawset(&vm->heap, vm->modules, JUST_OBJ(cache_key), *out_export);
    vm->heap.gc_suppress_depth--;
    return true;
}

bool just_require_resolve_path(
    JustVM* vm,
    const char* specifier,
    char* out_path,
    size_t out_size
) {
    const char* root = (vm->project_root != nullptr) ? vm->project_root->chars : ".";

    // 1. Self folder module: `self/...` -> MUST have `init.jus` inside the folder!
    if (strncmp(specifier, "self/", 5) == 0) {
        const char* sub = specifier + 5;
        snprintf(out_path, out_size, "%s/%s/init.jus", root, sub);
        if (!just_path_is_file(out_path)) {
            just_vm_runtime_error(vm, "require('%s'): expected '%s/init.jus' to exist.", specifier, sub);
            return false;
        }
        return true;
    }

    // 2. Relative path: `./...` or `../...`
    if (strncmp(specifier, "./", 2) == 0 || strncmp(specifier, "../", 3) == 0) {
        const char* caller_dir = root;
        JustObjThread* t = vm->current_thread;
        if (t != nullptr && t->frame_count > 0) {
            JustObjClosure* cl = t->frames[t->frame_count - 1].closure;
            if (cl != nullptr && cl->module_dir != nullptr) {
                caller_dir = cl->module_dir->chars;
            }
        }
        if (!just_path_resolve_candidate(caller_dir, specifier, out_path, out_size)) {
            just_vm_runtime_error(vm, "Module not found: '%s'.", specifier);
            return false;
        }
        return true;
    }

    // 3. Bare package name (e.g. `require("json")`, `require("http/client")`)
    char pkg_dir[PATH_MAX];
    snprintf(pkg_dir, sizeof(pkg_dir), "%s/packages", root);
    if (!just_path_resolve_candidate(pkg_dir, specifier, out_path, out_size)) {
        just_vm_runtime_error(vm, "Module not found: '%s'.", specifier);
        return false;
    }
    return true;
}
