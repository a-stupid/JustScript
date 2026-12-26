#ifndef JUST_PARSER_H
#define JUST_PARSER_H

#include "arena.h"
#include "ast.h"
#include "common.h"

typedef struct {
    bool had_error;
    char error_message[256];
    int error_line;
    int error_column;
} JustParseResult;

[[nodiscard]] JustParseResult just_parse(const char* source, JustArena* arena, JustProgram* out_program);
[[nodiscard]] JustParseResult just_parse_tolerant(const char* source, JustArena* arena, JustProgram* out_program);

#endif // JUST_PARSER_H
