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
    TOK_DOT_DOT_EQUAL,
    TOK_COLON,
    TOK_SEMICOLON,
    TOK_QUESTION,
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

    // Keywords
    TOK_PUBLIC,
    TOK_LOCAL,
    TOK_CONST,
    TOK_READONLY,
    TOK_FUNCTION,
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

typedef struct {
    const char* start;
    const char* current;
    const char* line_start;
    int line;
} JustLexer;

void just_lexer_init(JustLexer* lexer, const char* source);
[[nodiscard]] JustToken just_lexer_next(JustLexer* lexer);
[[nodiscard]] const char* just_token_type_name(JustTokenType type);

#endif // JUST_LEXER_H
