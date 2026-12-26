#ifndef JUST_LEXER_H
#define JUST_LEXER_H

#include "common.h"

typedef enum : uint8_t {
    // Delimiters
    TOK_LPAREN = 0,
    TOK_RPAREN,
    TOK_LBRACE,
    TOK_RBRACE,
    TOK_LBRACKET,
    TOK_RBRACKET,
    TOK_COMMA,
    TOK_DOT,
    TOK_DOT_DOT,
    TOK_DOT_DOT_DOT,
    TOK_DOT_DOT_EQUAL,
    TOK_COLON,
    TOK_COLON_EQUAL,
    TOK_SEMICOLON,
    TOK_QUESTION,
    TOK_QUESTION_DOT,
    TOK_QUESTION_QUESTION,
    TOK_HASH,

    // Arithmetic & Compound Assignment
    TOK_PLUS,
    TOK_PLUS_EQUAL,
    TOK_MINUS,
    TOK_MINUS_EQUAL,
    TOK_STAR,
    TOK_STAR_EQUAL,
    TOK_SLASH,
    TOK_SLASH_EQUAL,
    TOK_PERCENT,
    TOK_PERCENT_EQUAL,

    // Bitwise & Compound Assignment
    TOK_AMP,
    TOK_AMP_EQUAL,
    TOK_AMP_AMP,
    TOK_PIPE,
    TOK_PIPE_EQUAL,
    TOK_PIPE_PIPE,
    TOK_CARET,
    TOK_CARET_EQUAL,
    TOK_TILDE,
    TOK_LESS_LESS,
    TOK_LESS_LESS_EQUAL,
    TOK_GREATER_GREATER,
    TOK_GREATER_GREATER_EQUAL,

    // Comparison, Assignment & Arrows
    TOK_BANG,
    TOK_BANG_EQUAL,
    TOK_EQUAL,
    TOK_EQUAL_EQUAL,
    TOK_ARROW, // =>
    TOK_LESS,
    TOK_LESS_EQUAL,
    TOK_GREATER,
    TOK_GREATER_EQUAL,

    // Literals & Identifiers
    TOK_IDENT,
    TOK_NUMBER,
    TOK_STRING,
    TOK_TEMPLATE_STRING, // `plain` (no interpolation)
    TOK_TEMPLATE_HEAD,   // `text ${
    TOK_TEMPLATE_MIDDLE, // } text ${
    TOK_TEMPLATE_TAIL,   // } text`

    // Keywords
    TOK_PUBLIC,
    TOK_CONST,
    TOK_READONLY,
    TOK_FUNCTION,
    TOK_ENUM,
    TOK_RETURN,
    TOK_IF,
    TOK_ELSE,
    TOK_MATCH,
    TOK_WHILE,
    TOK_DO,
    TOK_FOR,
    TOK_IN,
    TOK_BREAK,
    TOK_CONTINUE,
    TOK_TRUE,
    TOK_FALSE,
    TOK_NIL,

    TOK_EOF,
    TOK_ERROR,
} JustTokenType;

typedef struct {
    JustTokenType type;
    const char* start;
    size_t length;
    int line;
    int column;
} JustToken;

enum : size_t {
    JUST_MAX_TEMPLATE_DEPTH = 16,
};

typedef struct {
    const char* start;
    const char* current;
    const char* line_start;
    int line;
    int template_brace_depth[JUST_MAX_TEMPLATE_DEPTH];
    int template_depth;
} JustLexer;

void just_lexer_init(JustLexer* lexer, const char* source);
[[nodiscard]] JustToken just_lexer_next(JustLexer* lexer);
[[nodiscard]] const char* just_token_type_name(JustTokenType type);

#endif // JUST_LEXER_H
