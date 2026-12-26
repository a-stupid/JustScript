#ifndef JUST_STDLIB_INTERNAL_H
#define JUST_STDLIB_INTERNAL_H

#include "vm.h"

static inline void just_stdlib_set_fn(
    JustVM* vm,
    JustObjTable* tbl,
    const char* name,
    JustNativeFn fn
) {
    JustObjString* k = just_string_from_cstr(&vm->heap, name);
    JustObjNative* n = just_native_new(&vm->heap, fn, k);
    (void)just_table_rawset(&vm->heap, tbl, JUST_OBJ(k), JUST_OBJ(n));
}

static inline void just_stdlib_set_num(
    JustVM* vm,
    JustObjTable* tbl,
    const char* name,
    double val
) {
    JustObjString* k = just_string_from_cstr(&vm->heap, name);
    (void)just_table_rawset(&vm->heap, tbl, JUST_OBJ(k), JUST_NUMBER(val));
}

// Per-library module builders
[[nodiscard]] JustObjTable* just_build_std_math(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_number_methods(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_string(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_table(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_io(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_os(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_json(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_coroutine(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_task(JustVM* vm);
[[nodiscard]] JustObjTable* just_build_std_debug(JustVM* vm);

#endif // JUST_STDLIB_INTERNAL_H
