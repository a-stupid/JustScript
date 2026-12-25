#include "lexer.h"

#include <string.h>

void just_lexer_init(JustLexer* lexer, const char* source) {
    lexer->start = source;
    lexer->current = source;
    lexer->line_start = source;
    lexer->line = 1;
    lexer->template_depth = 0;
}

static bool is_at_end(const JustLexer* lexer) {
    return *lexer->current == '\0';
}

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_hex_digit(char c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static char advance(JustLexer* lexer) {
    char c = *lexer->current++;
    if (c == '\n') {
        lexer->line++;
        lexer->line_start = lexer->current;
    }
    return c;
}

static char peek(const JustLexer* lexer) {
    return *lexer->current;
}

static char peek_next(const JustLexer* lexer) {
    if (is_at_end(lexer)) {
        return '\0';
    }
    return lexer->current[1];
}

static bool match_char(JustLexer* lexer, char expected) {
    if (is_at_end(lexer) || *lexer->current != expected) {
        return false;
    }
    (void)advance(lexer);
    return true;
}

static JustToken make_token(const JustLexer* lexer, JustTokenType type) {
    int col = (int)(lexer->start - lexer->line_start) + 1;
    if (col < 1) {
        col = 1;
    }
    return (JustToken){
        .type = type,
        .start = lexer->start,
        .length = (size_t)(lexer->current - lexer->start),
        .line = lexer->line,
        .column = col,
    };
}

static JustToken error_token(const JustLexer* lexer, const char* message) {
    int col = (int)(lexer->start - lexer->line_start) + 1;
    if (col < 1) {
        col = 1;
    }
    return (JustToken){
        .type = TOK_ERROR,
        .start = message,
        .length = strlen(message),
        .line = lexer->line,
        .column = col,
    };
}

static bool skip_whitespace_and_comments(JustLexer* lexer) {
    for (;;) {
        char c = peek(lexer);
        switch (c) {
            case ' ':
            case '\r':
            case '\t':
            case '\n':
                (void)advance(lexer);
                break;
            case '/':
                if (peek_next(lexer) == '/') {
                    while (!is_at_end(lexer) && peek(lexer) != '\n') {
                        (void)advance(lexer);
                    }
                } else if (peek_next(lexer) == '*') {
                    (void)advance(lexer);
                    (void)advance(lexer);
                    bool closed = false;
                    while (!is_at_end(lexer)) {
                        if (peek(lexer) == '*' && peek_next(lexer) == '/') {
                            (void)advance(lexer);
                            (void)advance(lexer);
                            closed = true;
                            break;
                        }
                        (void)advance(lexer);
                    }
                    if (!closed) {
                        return false;
                    }
                } else {
                    return true;
                }
                break;
            default:
                return true;
        }
    }
}

static JustTokenType check_keyword(
    const JustLexer* lexer,
    size_t offset,
    size_t length,
    const char* rest,
    JustTokenType type
) {
    if ((size_t)(lexer->current - lexer->start) == offset + length &&
        memcmp(lexer->start + offset, rest, length) == 0) {
        return type;
    }
    return TOK_IDENT;
}

static JustTokenType identifier_type(const JustLexer* lexer) {
    switch (lexer->start[0]) {
        case 'b': return check_keyword(lexer, 1, 4, "reak", TOK_BREAK);
        case 'c':
            if (lexer->current - lexer->start > 2 && lexer->start[1] == 'o' && lexer->start[2] == 'n') {
                if (lexer->current - lexer->start == 5) {
                    return check_keyword(lexer, 3, 2, "st", TOK_CONST);
                }
                return check_keyword(lexer, 3, 5, "tinue", TOK_CONTINUE);
            }
            break;
        case 'd': return check_keyword(lexer, 1, 1, "o", TOK_DO);
        case 'e':
            if (lexer->current - lexer->start > 1) {
                if (lexer->start[1] == 'l') return check_keyword(lexer, 2, 2, "se", TOK_ELSE);
                if (lexer->start[1] == 'n') return check_keyword(lexer, 2, 2, "um", TOK_ENUM);
            }
            break;
        case 'f':
            if (lexer->current - lexer->start > 1) {
                switch (lexer->start[1]) {
                    case 'a': return check_keyword(lexer, 2, 3, "lse", TOK_FALSE);
                    case 'o': return check_keyword(lexer, 2, 1, "r", TOK_FOR);
                    case 'u': return check_keyword(lexer, 2, 6, "nction", TOK_FUNCTION);
                }
            }
            break;
        case 'i':
            if (lexer->current - lexer->start == 2) {
                if (lexer->start[1] == 'f') return TOK_IF;
                if (lexer->start[1] == 'n') return TOK_IN;
            }
            break;
        case 'l': return check_keyword(lexer, 1, 4, "ocal", TOK_LOCAL);
        case 'm': return check_keyword(lexer, 1, 4, "atch", TOK_MATCH);
        case 'n': return check_keyword(lexer, 1, 2, "il", TOK_NIL);
        case 'p': return check_keyword(lexer, 1, 5, "ublic", TOK_PUBLIC);
        case 'r':
            if (lexer->current - lexer->start > 2 && lexer->start[1] == 'e') {
                if (lexer->start[2] == 'a') return check_keyword(lexer, 3, 5, "donly", TOK_READONLY);
                if (lexer->start[2] == 't') return check_keyword(lexer, 3, 3, "urn", TOK_RETURN);
            }
            break;
        case 't': return check_keyword(lexer, 1, 3, "rue", TOK_TRUE);
        case 'w': return check_keyword(lexer, 1, 4, "hile", TOK_WHILE);
    }
    return TOK_IDENT;
}

static JustToken scan_identifier(JustLexer* lexer) {
    while (is_alpha(peek(lexer)) || is_digit(peek(lexer))) {
        (void)advance(lexer);
    }
    return make_token(lexer, identifier_type(lexer));
}

static JustToken scan_number(JustLexer* lexer) {
    // Support 0x... hex and 0b... binary literals for bitwise work.
    if (lexer->start[0] == '0' && (peek(lexer) == 'x' || peek(lexer) == 'X')) {
        (void)advance(lexer);
        if (!is_hex_digit(peek(lexer))) {
            return error_token(lexer, "Expected hexadecimal digits after '0x'.");
        }
        while (is_hex_digit(peek(lexer)) || peek(lexer) == '_') {
            (void)advance(lexer);
        }
        return make_token(lexer, TOK_NUMBER);
    }
    if (lexer->start[0] == '0' && (peek(lexer) == 'b' || peek(lexer) == 'B')) {
        (void)advance(lexer);
        if (peek(lexer) != '0' && peek(lexer) != '1') {
            return error_token(lexer, "Expected binary digits after '0b'.");
        }
        while (peek(lexer) == '0' || peek(lexer) == '1' || peek(lexer) == '_') {
            (void)advance(lexer);
        }
        return make_token(lexer, TOK_NUMBER);
    }

    while (is_digit(peek(lexer)) || peek(lexer) == '_') {
        (void)advance(lexer);
    }

    if (peek(lexer) == '.' && is_digit(peek_next(lexer))) {
        (void)advance(lexer);
        while (is_digit(peek(lexer)) || peek(lexer) == '_') {
            (void)advance(lexer);
        }
    }

    if (peek(lexer) == 'e' || peek(lexer) == 'E') {
        (void)advance(lexer);
        if (peek(lexer) == '+' || peek(lexer) == '-') {
            (void)advance(lexer);
        }
        if (!is_digit(peek(lexer))) {
            return error_token(lexer, "Expected exponent digits after 'e'.");
        }
        while (is_digit(peek(lexer)) || peek(lexer) == '_') {
            (void)advance(lexer);
        }
    }

    return make_token(lexer, TOK_NUMBER);
}

static JustToken scan_string(JustLexer* lexer, char quote) {
    while (!is_at_end(lexer) && peek(lexer) != quote) {
        if (peek(lexer) == '\\') {
            (void)advance(lexer);
            if (!is_at_end(lexer)) {
                (void)advance(lexer);
            }
        } else {
            (void)advance(lexer);
        }
    }

    if (is_at_end(lexer)) {
        return error_token(lexer, "Unterminated string literal.");
    }

    (void)advance(lexer); // closing quote
    return make_token(lexer, TOK_STRING);
}

static JustToken scan_template_chunk(JustLexer* lexer, bool is_head) {
    while (!is_at_end(lexer)) {
        char c = peek(lexer);
        if (c == '`') {
            (void)advance(lexer);
            if (!is_head && lexer->template_depth > 0) {
                lexer->template_depth--;
            }
            return make_token(lexer, is_head ? TOK_TEMPLATE_STRING : TOK_TEMPLATE_TAIL);
        }
        if (c == '$' && peek_next(lexer) == '{') {
            (void)advance(lexer); // '$'
            (void)advance(lexer); // '{'
            if (is_head) {
                if (lexer->template_depth >= (int)JUST_MAX_TEMPLATE_DEPTH) {
                    return error_token(lexer, "Template string nesting too deep.");
                }
                lexer->template_brace_depth[lexer->template_depth++] = 0;
            }
            return make_token(lexer, is_head ? TOK_TEMPLATE_HEAD : TOK_TEMPLATE_MIDDLE);
        }
        if (c == '\\') {
            (void)advance(lexer);
            if (!is_at_end(lexer)) {
                (void)advance(lexer);
            }
        } else {
            (void)advance(lexer);
        }
    }
    return error_token(lexer, "Unterminated template string literal.");
}

JustToken just_lexer_next(JustLexer* lexer) {
    if (!skip_whitespace_and_comments(lexer)) {
        lexer->start = lexer->current;
        return error_token(lexer, "Unterminated block comment.");
    }

    lexer->start = lexer->current;
    if (is_at_end(lexer)) {
        return make_token(lexer, TOK_EOF);
    }

    char c = advance(lexer);
    if (is_alpha(c)) return scan_identifier(lexer);
    if (is_digit(c)) return scan_number(lexer);

    switch (c) {
        case '(': return make_token(lexer, TOK_LPAREN);
        case ')': return make_token(lexer, TOK_RPAREN);
        case '{':
            if (lexer->template_depth > 0) {
                lexer->template_brace_depth[lexer->template_depth - 1]++;
            }
            return make_token(lexer, TOK_LBRACE);
        case '}':
            if (lexer->template_depth > 0) {
                if (lexer->template_brace_depth[lexer->template_depth - 1] > 0) {
                    lexer->template_brace_depth[lexer->template_depth - 1]--;
                    return make_token(lexer, TOK_RBRACE);
                }
                return scan_template_chunk(lexer, false);
            }
            return make_token(lexer, TOK_RBRACE);
        case '[': return make_token(lexer, TOK_LBRACKET);
        case ']': return make_token(lexer, TOK_RBRACKET);
        case ',': return make_token(lexer, TOK_COMMA);
        case ':': return make_token(lexer, TOK_COLON);
        case ';': return make_token(lexer, TOK_SEMICOLON);
        case '?':
            if (match_char(lexer, '.')) return make_token(lexer, TOK_QUESTION_DOT);
            if (match_char(lexer, '?')) return make_token(lexer, TOK_QUESTION_QUESTION);
            return make_token(lexer, TOK_QUESTION);
        case '#': return make_token(lexer, TOK_HASH);
        case '~': return make_token(lexer, TOK_TILDE);

        case '.':
            if (match_char(lexer, '.')) {
                if (match_char(lexer, '.')) return make_token(lexer, TOK_DOT_DOT_DOT);
                return make_token(lexer, match_char(lexer, '=') ? TOK_DOT_DOT_EQUAL : TOK_DOT_DOT);
            }
            return make_token(lexer, TOK_DOT);

        case '+': return make_token(lexer, match_char(lexer, '=') ? TOK_PLUS_EQUAL : TOK_PLUS);
        case '-': return make_token(lexer, match_char(lexer, '=') ? TOK_MINUS_EQUAL : TOK_MINUS);
        case '*': return make_token(lexer, match_char(lexer, '=') ? TOK_STAR_EQUAL : TOK_STAR);
        case '/': return make_token(lexer, match_char(lexer, '=') ? TOK_SLASH_EQUAL : TOK_SLASH);
        case '%': return make_token(lexer, match_char(lexer, '=') ? TOK_PERCENT_EQUAL : TOK_PERCENT);
        case '^': return make_token(lexer, match_char(lexer, '=') ? TOK_CARET_EQUAL : TOK_CARET);

        case '&':
            if (match_char(lexer, '&')) return make_token(lexer, TOK_AMP_AMP);
            return make_token(lexer, match_char(lexer, '=') ? TOK_AMP_EQUAL : TOK_AMP);

        case '|':
            if (match_char(lexer, '|')) return make_token(lexer, TOK_PIPE_PIPE);
            return make_token(lexer, match_char(lexer, '=') ? TOK_PIPE_EQUAL : TOK_PIPE);

        case '!': return make_token(lexer, match_char(lexer, '=') ? TOK_BANG_EQUAL : TOK_BANG);

        case '=':
            if (match_char(lexer, '=')) return make_token(lexer, TOK_EQUAL_EQUAL);
            if (match_char(lexer, '>')) return make_token(lexer, TOK_ARROW);
            return make_token(lexer, TOK_EQUAL);

        case '<':
            if (match_char(lexer, '<')) {
                return make_token(lexer, match_char(lexer, '=') ? TOK_LESS_LESS_EQUAL : TOK_LESS_LESS);
            }
            return make_token(lexer, match_char(lexer, '=') ? TOK_LESS_EQUAL : TOK_LESS);

        case '>':
            if (match_char(lexer, '>')) {
                return make_token(lexer, match_char(lexer, '=') ? TOK_GREATER_GREATER_EQUAL : TOK_GREATER_GREATER);
            }
            return make_token(lexer, match_char(lexer, '=') ? TOK_GREATER_EQUAL : TOK_GREATER);

        case '"':
        case '\'':
            return scan_string(lexer, c);

        case '`':
            return scan_template_chunk(lexer, true);
    }

    return error_token(lexer, "Unexpected character.");
}

const char* just_token_type_name(JustTokenType type) {
    switch (type) {
        case TOK_LPAREN: return "(";
        case TOK_RPAREN: return ")";
        case TOK_LBRACE: return "{";
        case TOK_RBRACE: return "}";
        case TOK_LBRACKET: return "[";
        case TOK_RBRACKET: return "]";
        case TOK_COMMA: return ",";
        case TOK_DOT: return ".";
        case TOK_DOT_DOT: return "..";
        case TOK_DOT_DOT_DOT: return "...";
        case TOK_DOT_DOT_EQUAL: return "..=";
        case TOK_COLON: return ":";
        case TOK_SEMICOLON: return ";";
        case TOK_QUESTION: return "?";
        case TOK_QUESTION_DOT: return "?.";
        case TOK_QUESTION_QUESTION: return "??";
        case TOK_HASH: return "#";
        case TOK_PLUS: return "+";
        case TOK_PLUS_EQUAL: return "+=";
        case TOK_MINUS: return "-";
        case TOK_MINUS_EQUAL: return "-=";
        case TOK_STAR: return "*";
        case TOK_STAR_EQUAL: return "*=";
        case TOK_SLASH: return "/";
        case TOK_SLASH_EQUAL: return "/=";
        case TOK_PERCENT: return "%";
        case TOK_PERCENT_EQUAL: return "%=";
        case TOK_AMP: return "&";
        case TOK_AMP_EQUAL: return "&=";
        case TOK_AMP_AMP: return "&&";
        case TOK_PIPE: return "|";
        case TOK_PIPE_EQUAL: return "|=";
        case TOK_PIPE_PIPE: return "||";
        case TOK_CARET: return "^";
        case TOK_CARET_EQUAL: return "^=";
        case TOK_TILDE: return "~";
        case TOK_LESS_LESS: return "<<";
        case TOK_LESS_LESS_EQUAL: return "<<=";
        case TOK_GREATER_GREATER: return ">>";
        case TOK_GREATER_GREATER_EQUAL: return ">>=";
        case TOK_BANG: return "!";
        case TOK_BANG_EQUAL: return "!=";
        case TOK_EQUAL: return "=";
        case TOK_EQUAL_EQUAL: return "==";
        case TOK_ARROW: return "=>";
        case TOK_LESS: return "<";
        case TOK_LESS_EQUAL: return "<=";
        case TOK_GREATER: return ">";
        case TOK_GREATER_EQUAL: return ">=";
        case TOK_IDENT: return "IDENT";
        case TOK_NUMBER: return "NUMBER";
        case TOK_STRING: return "STRING";
        case TOK_TEMPLATE_STRING: return "TEMPLATE_STRING";
        case TOK_TEMPLATE_HEAD: return "TEMPLATE_HEAD";
        case TOK_TEMPLATE_MIDDLE: return "TEMPLATE_MIDDLE";
        case TOK_TEMPLATE_TAIL: return "TEMPLATE_TAIL";
        case TOK_PUBLIC: return "public";
        case TOK_LOCAL: return "local";
        case TOK_CONST: return "const";
        case TOK_READONLY: return "readonly";
        case TOK_FUNCTION: return "function";
        case TOK_ENUM: return "enum";
        case TOK_RETURN: return "return";
        case TOK_IF: return "if";
        case TOK_ELSE: return "else";
        case TOK_MATCH: return "match";
        case TOK_WHILE: return "while";
        case TOK_DO: return "do";
        case TOK_FOR: return "for";
        case TOK_IN: return "in";
        case TOK_BREAK: return "break";
        case TOK_CONTINUE: return "continue";
        case TOK_TRUE: return "true";
        case TOK_FALSE: return "false";
        case TOK_NIL: return "nil";
        case TOK_EOF: return "EOF";
        case TOK_ERROR: return "ERROR";
    }
    return "UNKNOWN";
}
