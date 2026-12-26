#ifndef JUST_PARSER_INTERNAL_H
#define JUST_PARSER_INTERNAL_H

#include "parser.h"

#include <stdio.h>
#include <string.h>

#include "lexer.h"

enum : size_t {
    JUST_MAX_PARAMS = 255,
    JUST_MAX_ARGS   = 255,
};

typedef struct {
    JustLexer lexer;
    JustArena* arena;
    JustToken previous;
    JustToken current;
    JustToken next;
    int ternary_then_depth;
    bool disallow_arrow_lambda;
    bool tolerant;
    bool stmt_errored;
    JustParseResult result;
} Parser;

void just_parser_error_at(Parser* p, JustToken token, const char* message);
void just_parser_advance(Parser* p);

static inline bool just_parser_check(const Parser* p, JustTokenType type) {
    return p->current.type == type;
}

static inline bool just_parser_check_next(const Parser* p, JustTokenType type) {
    return p->next.type == type;
}

static inline bool just_parser_match(Parser* p, JustTokenType type) {
    if (!just_parser_check(p, type)) {
        return false;
    }
    just_parser_advance(p);
    return true;
}

static inline void just_parser_consume(Parser* p, JustTokenType type, const char* message) {
    if (just_parser_check(p, type)) {
        just_parser_advance(p);
        return;
    }
    just_parser_error_at(p, p->current, message);
}

static inline bool just_parser_is_modifier_token(JustTokenType type) {
    return type == TOK_PUBLIC ||
           type == TOK_CONST || type == TOK_READONLY;
}

static inline bool just_parser_is_assignment_op(JustTokenType type) {
    switch (type) {
        case TOK_EQUAL:
        case TOK_PLUS_EQUAL:
        case TOK_MINUS_EQUAL:
        case TOK_STAR_EQUAL:
        case TOK_SLASH_EQUAL:
        case TOK_PERCENT_EQUAL:
        case TOK_DOT_DOT_EQUAL:
        case TOK_AMP_EQUAL:
        case TOK_PIPE_EQUAL:
        case TOK_CARET_EQUAL:
        case TOK_LESS_LESS_EQUAL:
        case TOK_GREATER_GREATER_EQUAL:
            return true;
        default:
            return false;
    }
}

// Cross-file parser entry points
JustExpr* just_parse_expression(Parser* p);
JustExpr* just_parse_make_string_expr(Parser* p, const char* chars, size_t length, int line);
JustParam* just_parse_param_list(
    Parser* p,
    bool prepend_self,
    int self_line,
    size_t* out_count,
    bool* out_is_variadic
);
JustStmt* just_parse_statement(Parser* p);
JustStmt* just_parse_block(Parser* p);

#endif // JUST_PARSER_INTERNAL_H
