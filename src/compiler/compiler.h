#ifndef JUST_COMPILER_H
#define JUST_COMPILER_H

#include "ast.h"
#include "common.h"
#include "memory.h"
#include "object.h"

typedef struct {
    bool had_error;
    char error_message[256];
} JustCompileResult;

[[nodiscard]] JustCompileResult just_compile_program_named(
    JustHeap* heap,
    const JustProgram* program,
    const char* source_name,
    JustObjFunction** out_function
);

[[nodiscard]] JustCompileResult just_compile_program(
    JustHeap* heap,
    const JustProgram* program,
    JustObjFunction** out_function
);

#endif // JUST_COMPILER_H
