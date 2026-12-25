#include "parser.h"

#include <stdio.h>
#include <stdlib.h>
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
    JustParseResult result;
} Parser;

static void error_at(Parser* p, JustToken token, const char* message) {
    if (p->result.had_error) {
        return;
    }
    p->result.had_error = true;
    p->result.error_line = token.line;
    p->result.error_column = token.column;
    snprintf(
        p->result.error_message,
        sizeof(p->result.error_message),
        "[line %d:%d] Parse error: %s",
        token.line,
        token.column,
        message
    );
}

static void advance(Parser* p) {
    p->previous = p->current;
    p->current = p->next;
    if (p->current.type == TOK_ERROR) {
        error_at(p, p->current, p->current.start);
    }
    if (p->next.type != TOK_EOF) {
        p->next = just_lexer_next(&p->lexer);
    }
}

static bool check(const Parser* p, JustTokenType type) {
    return p->current.type == type;
}

static bool check_next(const Parser* p, JustTokenType type) {
    return p->next.type == type;
}

static bool match(Parser* p, JustTokenType type) {
    if (!check(p, type)) {
        return false;
    }
    advance(p);
    return true;
}

static void consume(Parser* p, JustTokenType type, const char* message) {
    if (check(p, type)) {
        advance(p);
        return;
    }
    error_at(p, p->current, message);
}

static bool is_modifier_token(JustTokenType type) {
    return type == TOK_PUBLIC || type == TOK_LOCAL ||
           type == TOK_CONST || type == TOK_READONLY;
}

static bool is_assignment_op(JustTokenType type) {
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

static JustExpr* parse_expression(Parser* p);
static JustStmt* parse_statement(Parser* p);
static JustStmt* parse_block(Parser* p);

static double parse_number_token(JustToken token) {
    char buf[128];
    size_t out = 0;
    for (size_t i = 0; i < token.length && out + 1 < sizeof(buf); i++) {
        if (token.start[i] != '_') {
            buf[out++] = token.start[i];
        }
    }
    buf[out] = '\0';

    if (out >= 2 && buf[0] == '0' && (buf[1] == 'x' || buf[1] == 'X')) {
        uint64_t val = strtoull(buf + 2, nullptr, 16);
        return (double)val;
    }
    if (out >= 2 && buf[0] == '0' && (buf[1] == 'b' || buf[1] == 'B')) {
        uint64_t val = strtoull(buf + 2, nullptr, 2);
        return (double)val;
    }
    return strtod(buf, nullptr);
}

static char* unescape_string(Parser* p, JustToken token, size_t* out_length) {
    const char* raw = token.start + 1;
    size_t raw_len = token.length >= 2 ? token.length - 2 : 0;
    char* buf = (char*)just_arena_alloc(p->arena, raw_len + 1);

    size_t j = 0;
    for (size_t i = 0; i < raw_len; i++) {
        if (raw[i] == '\\' && i + 1 < raw_len) {
            i++;
            switch (raw[i]) {
                case 'n':  buf[j++] = '\n'; break;
                case 'r':  buf[j++] = '\r'; break;
                case 't':  buf[j++] = '\t'; break;
                case '\\': buf[j++] = '\\'; break;
                case '"':  buf[j++] = '"';  break;
                case '\'': buf[j++] = '\''; break;
                case '0':  buf[j++] = '\0'; break;
                default:   buf[j++] = raw[i]; break;
            }
        } else {
            buf[j++] = raw[i];
        }
    }
    buf[j] = '\0';
    *out_length = j;
    return buf;
}

static JustIdent* parse_param_list(Parser* p, size_t* out_count) {
    JustIdent temp[JUST_MAX_PARAMS];
    size_t count = 0;

    if (!check(p, TOK_RPAREN)) {
        do {
            if (count >= JUST_MAX_PARAMS) {
                error_at(p, p->current, "Too many function parameters (max 255).");
                break;
            }
            consume(p, TOK_IDENT, "Expected parameter name.");
            temp[count++] = (JustIdent){
                .name = p->previous.start,
                .length = p->previous.length,
                .line = p->previous.line,
            };
        } while (match(p, TOK_COMMA));
    }

    *out_count = count;
    if (count == 0) {
        return nullptr;
    }
    JustIdent* arr = (JustIdent*)just_arena_alloc(p->arena, sizeof(JustIdent) * count);
    memcpy(arr, temp, sizeof(JustIdent) * count);
    return arr;
}

static JustExpr* parse_function_expr(Parser* p, int line) {
    consume(p, TOK_LPAREN, "Expected '(' after 'function'.");
    size_t param_count = 0;
    JustIdent* params = parse_param_list(p, &param_count);
    consume(p, TOK_RPAREN, "Expected ')' after parameters.");
    consume(p, TOK_LBRACE, "Expected '{' before function body.");
    JustStmt* body = parse_block(p);

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_FUNCTION;
    expr->line = line;
    expr->as.function.params = params;
    expr->as.function.param_count = param_count;
    expr->as.function.body = body;
    return expr;
}

static JustExpr* parse_match_expr(Parser* p, int line) {
    consume(p, TOK_LPAREN, "Expected '(' after 'match'.");
    JustExpr* subject = parse_expression(p);
    consume(p, TOK_RPAREN, "Expected ')' after match subject.");
    consume(p, TOK_LBRACE, "Expected '{' before match arms.");

    JustMatchArm temp_arms[128];
    size_t arm_count = 0;

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->result.had_error) {
        if (arm_count >= 128) {
            error_at(p, p->current, "Too many arms in match expression (max 128).");
            break;
        }
        JustMatchArm arm = {0};
        arm.line = p->current.line;

        if (check(p, TOK_IDENT) && p->current.length == 1 && p->current.start[0] == '_') {
            advance(p);
            arm.is_wildcard = true;
        } else {
            JustExpr* temp_pats[32];
            size_t pat_count = 0;
            do {
                if (pat_count >= 32) {
                    error_at(p, p->current, "Too many patterns in single match arm (max 32).");
                    break;
                }
                temp_pats[pat_count++] = parse_expression(p);
            } while (match(p, TOK_COMMA));

            arm.pattern_count = pat_count;
            arm.patterns = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*) * pat_count);
            memcpy(arm.patterns, temp_pats, sizeof(JustExpr*) * pat_count);
        }

        consume(p, TOK_ARROW, "Expected '=>' after match pattern.");
        if (match(p, TOK_LBRACE)) {
            arm.body_block = parse_block(p);
        } else {
            arm.body_expr = parse_expression(p);
        }

        // Optional trailing comma or semicolon between arms.
        (void)match(p, TOK_COMMA);
        (void)match(p, TOK_SEMICOLON);
        temp_arms[arm_count++] = arm;
    }

    consume(p, TOK_RBRACE, "Expected '}' after match arms.");

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_MATCH;
    expr->line = line;
    expr->as.match_expr.subject = subject;
    expr->as.match_expr.arm_count = arm_count;
    if (arm_count > 0) {
        expr->as.match_expr.arms = (JustMatchArm*)just_arena_alloc(p->arena, sizeof(JustMatchArm) * arm_count);
        memcpy(expr->as.match_expr.arms, temp_arms, sizeof(JustMatchArm) * arm_count);
    }
    return expr;
}

static JustExpr* make_string_expr(Parser* p, const char* chars, size_t length, int line) {
    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_STRING;
    expr->line = line;
    expr->as.string.chars = chars;
    expr->as.string.length = length;
    return expr;
}

static JustExpr* make_number_expr(Parser* p, double num, int line) {
    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_NUMBER;
    expr->line = line;
    expr->as.number = num;
    return expr;
}

static JustExpr* parse_table_literal(Parser* p, int line) {
    JustTableField temp[256];
    size_t count = 0;
    size_t seq_index = 0;

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->result.had_error) {
        if (count >= 256) {
            error_at(p, p->current, "Too many fields in table literal (max 256).");
            break;
        }
        JustExpr* key = nullptr;
        JustExpr* val = nullptr;

        if (match(p, TOK_LBRACKET)) {
            key = parse_expression(p);
            consume(p, TOK_RBRACKET, "Expected ']' after computed table key.");
            consume(p, TOK_COLON, "Expected ':' after computed table key.");
            val = parse_expression(p);
        } else if (check(p, TOK_IDENT) && check_next(p, TOK_COLON)) {
            JustToken k = p->current;
            advance(p); // ident
            advance(p); // ':'
            key = make_string_expr(p, k.start, k.length, k.line);
            val = parse_expression(p);
        } else {
            // Sequential array-style entry inside { ... }
            key = make_number_expr(p, (double)(seq_index++), p->current.line);
            val = parse_expression(p);
        }

        temp[count++] = (JustTableField){ .key = key, .value = val };
        if (!match(p, TOK_COMMA)) {
            break;
        }
    }

    consume(p, TOK_RBRACE, "Expected '}' after table literal.");

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_TABLE_LITERAL;
    expr->line = line;
    expr->as.table_lit.field_count = count;
    if (count > 0) {
        expr->as.table_lit.fields = (JustTableField*)just_arena_alloc(p->arena, sizeof(JustTableField) * count);
        memcpy(expr->as.table_lit.fields, temp, sizeof(JustTableField) * count);
    }
    return expr;
}

static JustExpr* parse_array_literal(Parser* p, int line) {
    JustTableField temp[256];
    size_t count = 0;

    while (!check(p, TOK_RBRACKET) && !check(p, TOK_EOF) && !p->result.had_error) {
        if (count >= 256) {
            error_at(p, p->current, "Too many elements in array literal (max 256).");
            break;
        }
        JustExpr* key = make_number_expr(p, (double)count, p->current.line);
        JustExpr* val = parse_expression(p);
        temp[count++] = (JustTableField){ .key = key, .value = val };
        if (!match(p, TOK_COMMA)) {
            break;
        }
    }

    consume(p, TOK_RBRACKET, "Expected ']' after array literal.");

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_TABLE_LITERAL;
    expr->line = line;
    expr->as.table_lit.field_count = count;
    if (count > 0) {
        expr->as.table_lit.fields = (JustTableField*)just_arena_alloc(p->arena, sizeof(JustTableField) * count);
        memcpy(expr->as.table_lit.fields, temp, sizeof(JustTableField) * count);
    }
    return expr;
}

static JustExpr* parse_primary(Parser* p) {
    if (match(p, TOK_NIL)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_NIL;
        expr->line = p->previous.line;
        return expr;
    }
    if (match(p, TOK_TRUE) || match(p, TOK_FALSE)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_BOOL;
        expr->line = p->previous.line;
        expr->as.boolean = (p->previous.type == TOK_TRUE);
        return expr;
    }
    if (match(p, TOK_NUMBER)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_NUMBER;
        expr->line = p->previous.line;
        expr->as.number = parse_number_token(p->previous);
        return expr;
    }
    if (match(p, TOK_STRING)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_STRING;
        expr->line = p->previous.line;
        size_t len = 0;
        expr->as.string.chars = unescape_string(p, p->previous, &len);
        expr->as.string.length = len;
        return expr;
    }
    if (match(p, TOK_IDENT)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_IDENT;
        expr->line = p->previous.line;
        expr->as.ident = (JustIdent){
            .name = p->previous.start,
            .length = p->previous.length,
            .line = p->previous.line,
        };
        return expr;
    }
    if (match(p, TOK_FUNCTION)) {
        return parse_function_expr(p, p->previous.line);
    }
    if (match(p, TOK_MATCH)) {
        return parse_match_expr(p, p->previous.line);
    }
    if (match(p, TOK_LBRACE)) {
        return parse_table_literal(p, p->previous.line);
    }
    if (match(p, TOK_LBRACKET)) {
        return parse_array_literal(p, p->previous.line);
    }
    if (match(p, TOK_LPAREN)) {
        JustExpr* inner = parse_expression(p);
        consume(p, TOK_RPAREN, "Expected ')' after expression.");
        return inner;
    }

    error_at(p, p->current, "Expected expression.");
    return nullptr;
}

static JustExpr* parse_call(Parser* p) {
    JustExpr* expr = parse_primary(p);
    while (!p->result.had_error) {
        if (match(p, TOK_LPAREN)) {
            int line = p->previous.line;
            JustExpr* temp_args[JUST_MAX_ARGS];
            size_t arg_count = 0;

            if (!check(p, TOK_RPAREN)) {
                do {
                    if (arg_count >= JUST_MAX_ARGS) {
                        error_at(p, p->current, "Too many arguments in call (max 255).");
                        break;
                    }
                    temp_args[arg_count++] = parse_expression(p);
                } while (match(p, TOK_COMMA));
            }
            consume(p, TOK_RPAREN, "Expected ')' after arguments.");

            JustExpr* call = JUST_ARENA_NEW(p->arena, JustExpr);
            call->kind = EXPR_CALL;
            call->line = line;
            call->as.call.callee = expr;
            call->as.call.arg_count = arg_count;
            if (arg_count > 0) {
                call->as.call.args = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*) * arg_count);
                memcpy(call->as.call.args, temp_args, sizeof(JustExpr*) * arg_count);
            }
            expr = call;
        } else if (match(p, TOK_DOT)) {
            int line = p->previous.line;
            consume(p, TOK_IDENT, "Expected property name after '.'.");
            JustExpr* key = make_string_expr(p, p->previous.start, p->previous.length, p->previous.line);
            JustExpr* idx = JUST_ARENA_NEW(p->arena, JustExpr);
            idx->kind = EXPR_INDEX;
            idx->line = line;
            idx->as.index_expr.object = expr;
            idx->as.index_expr.key = key;
            expr = idx;
        } else if (match(p, TOK_LBRACKET)) {
            int line = p->previous.line;
            JustExpr* key = parse_expression(p);
            consume(p, TOK_RBRACKET, "Expected ']' after index expression.");
            JustExpr* idx = JUST_ARENA_NEW(p->arena, JustExpr);
            idx->kind = EXPR_INDEX;
            idx->line = line;
            idx->as.index_expr.object = expr;
            idx->as.index_expr.key = key;
            expr = idx;
        } else {
            break;
        }
    }
    return expr;
}

static JustExpr* parse_unary(Parser* p) {
    if (match(p, TOK_MINUS) || match(p, TOK_BANG) || match(p, TOK_TILDE) || match(p, TOK_HASH)) {
        JustToken op = p->previous;
        JustExpr* operand = parse_unary(p);
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_UNARY;
        expr->line = op.line;
        expr->as.unary.op = op.type;
        expr->as.unary.operand = operand;
        return expr;
    }
    return parse_call(p);
}

static JustExpr* make_binary(Parser* p, JustToken op, JustExpr* left, JustExpr* right) {
    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_BINARY;
    expr->line = op.line;
    expr->as.binary.op = op.type;
    expr->as.binary.left = left;
    expr->as.binary.right = right;
    return expr;
}

static JustExpr* parse_factor(Parser* p) {
    JustExpr* expr = parse_unary(p);
    while (match(p, TOK_STAR) || match(p, TOK_SLASH) || match(p, TOK_PERCENT)) {
        JustToken op = p->previous;
        JustExpr* right = parse_unary(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_term(Parser* p) {
    JustExpr* expr = parse_factor(p);
    while (match(p, TOK_PLUS) || match(p, TOK_MINUS)) {
        JustToken op = p->previous;
        JustExpr* right = parse_factor(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_concat(Parser* p) {
    JustExpr* expr = parse_term(p);
    while (match(p, TOK_DOT_DOT)) {
        JustToken op = p->previous;
        JustExpr* right = parse_term(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_shift(Parser* p) {
    JustExpr* expr = parse_concat(p);
    while (match(p, TOK_LESS_LESS) || match(p, TOK_GREATER_GREATER)) {
        JustToken op = p->previous;
        JustExpr* right = parse_concat(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_comparison(Parser* p) {
    JustExpr* expr = parse_shift(p);
    while (match(p, TOK_LESS) || match(p, TOK_LESS_EQUAL) ||
           match(p, TOK_GREATER) || match(p, TOK_GREATER_EQUAL)) {
        JustToken op = p->previous;
        JustExpr* right = parse_shift(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_equality(Parser* p) {
    JustExpr* expr = parse_comparison(p);
    while (match(p, TOK_EQUAL_EQUAL) || match(p, TOK_BANG_EQUAL)) {
        JustToken op = p->previous;
        JustExpr* right = parse_comparison(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_bit_and(Parser* p) {
    JustExpr* expr = parse_equality(p);
    while (match(p, TOK_AMP)) {
        JustToken op = p->previous;
        JustExpr* right = parse_equality(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_bit_xor(Parser* p) {
    JustExpr* expr = parse_bit_and(p);
    while (match(p, TOK_CARET)) {
        JustToken op = p->previous;
        JustExpr* right = parse_bit_and(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_bit_or(Parser* p) {
    JustExpr* expr = parse_bit_xor(p);
    while (match(p, TOK_PIPE)) {
        JustToken op = p->previous;
        JustExpr* right = parse_bit_xor(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_logical_and(Parser* p) {
    JustExpr* expr = parse_bit_or(p);
    while (match(p, TOK_AMP_AMP)) {
        JustToken op = p->previous;
        JustExpr* right = parse_bit_or(p);
        JustExpr* node = JUST_ARENA_NEW(p->arena, JustExpr);
        node->kind = EXPR_LOGICAL;
        node->line = op.line;
        node->as.logical.op = op.type;
        node->as.logical.left = expr;
        node->as.logical.right = right;
        expr = node;
    }
    return expr;
}

static JustExpr* parse_logical_or(Parser* p) {
    JustExpr* expr = parse_logical_and(p);
    while (match(p, TOK_PIPE_PIPE)) {
        JustToken op = p->previous;
        JustExpr* right = parse_logical_and(p);
        JustExpr* node = JUST_ARENA_NEW(p->arena, JustExpr);
        node->kind = EXPR_LOGICAL;
        node->line = op.line;
        node->as.logical.op = op.type;
        node->as.logical.left = expr;
        node->as.logical.right = right;
        expr = node;
    }
    return expr;
}

static JustExpr* parse_ternary(Parser* p) {
    JustExpr* expr = parse_logical_or(p);
    if (match(p, TOK_QUESTION)) {
        JustToken q = p->previous;
        JustExpr* then_branch = parse_expression(p);
        consume(p, TOK_COLON, "Expected ':' in ternary expression.");
        JustExpr* else_branch = parse_ternary(p);
        JustExpr* node = JUST_ARENA_NEW(p->arena, JustExpr);
        node->kind = EXPR_TERNARY;
        node->line = q.line;
        node->as.ternary.condition = expr;
        node->as.ternary.then_branch = then_branch;
        node->as.ternary.else_branch = else_branch;
        return node;
    }
    return expr;
}

static JustExpr* parse_assignment(Parser* p) {
    JustExpr* expr = parse_ternary(p);
    if (is_assignment_op(p->current.type)) {
        JustToken op = p->current;
        advance(p);
        JustExpr* value = parse_assignment(p);
        if (expr != nullptr && expr->kind == EXPR_IDENT) {
            JustExpr* assign = JUST_ARENA_NEW(p->arena, JustExpr);
            assign->kind = EXPR_ASSIGN;
            assign->line = op.line;
            assign->as.assign.op = op.type;
            assign->as.assign.target = expr->as.ident;
            assign->as.assign.value = value;
            return assign;
        }
        if (expr != nullptr && expr->kind == EXPR_INDEX) {
            JustExpr* set_idx = JUST_ARENA_NEW(p->arena, JustExpr);
            set_idx->kind = EXPR_SET_INDEX;
            set_idx->line = op.line;
            set_idx->as.set_index.op = op.type;
            set_idx->as.set_index.object = expr->as.index_expr.object;
            set_idx->as.set_index.key = expr->as.index_expr.key;
            set_idx->as.set_index.value = value;
            return set_idx;
        }
        error_at(p, op, "Invalid assignment target.");
        return nullptr;
    }
    return expr;
}

static JustExpr* parse_expression(Parser* p) {
    return parse_assignment(p);
}

static JustStmt* parse_block(Parser* p) {
    int line = p->previous.line;
    JustStmt* block = JUST_ARENA_NEW(p->arena, JustStmt);
    block->kind = STMT_BLOCK;
    block->line = line;

    JustStmt* tail = nullptr;
    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->result.had_error) {
        if (match(p, TOK_SEMICOLON)) {
            continue;
        }
        JustStmt* s = parse_statement(p);
        if (p->result.had_error || s == nullptr) {
            break;
        }
        if (block->as.block.head == nullptr) {
            block->as.block.head = s;
            tail = s;
        } else {
            tail->next = s;
            tail = s;
        }
        block->as.block.count++;
    }
    consume(p, TOK_RBRACE, "Expected '}' after block.");
    return block;
}

static uint8_t parse_modifiers(Parser* p) {
    uint8_t mods = JUST_MOD_NONE;
    while (is_modifier_token(p->current.type)) {
        JustToken tok = p->current;
        advance(p);
        uint8_t bit = JUST_MOD_NONE;
        switch (tok.type) {
            case TOK_PUBLIC:   bit = JUST_MOD_PUBLIC; break;
            case TOK_LOCAL:    bit = JUST_MOD_LOCAL; break;
            case TOK_CONST:    bit = JUST_MOD_CONST; break;
            case TOK_READONLY: bit = JUST_MOD_READONLY; break;
            default: break;
        }
        if ((mods & bit) != 0) {
            error_at(p, tok, "Duplicate modifier.");
            return mods;
        }
        mods |= bit;
    }
    if ((mods & JUST_MOD_PUBLIC) && (mods & JUST_MOD_LOCAL)) {
        error_at(p, p->previous, "Cannot combine 'public' and 'local' modifiers.");
    }
    return mods;
}

static JustStmt* parse_function_decl(Parser* p, uint8_t modifiers, int line) {
    if ((modifiers & JUST_MOD_READONLY) != 0) {
        error_at(p, p->previous, "'readonly' cannot be applied to functions; use 'const' instead.");
    }
    consume(p, TOK_IDENT, "Expected function name.");
    JustIdent name = {
        .name = p->previous.start,
        .length = p->previous.length,
        .line = p->previous.line,
    };
    consume(p, TOK_LPAREN, "Expected '(' after function name.");
    size_t param_count = 0;
    JustIdent* params = parse_param_list(p, &param_count);
    consume(p, TOK_RPAREN, "Expected ')' after parameters.");
    consume(p, TOK_LBRACE, "Expected '{' before function body.");
    JustStmt* body = parse_block(p);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_FUNCTION;
    stmt->line = line;
    stmt->as.function_decl.modifiers = modifiers;
    stmt->as.function_decl.name = name;
    stmt->as.function_decl.params = params;
    stmt->as.function_decl.param_count = param_count;
    stmt->as.function_decl.body = body;
    return stmt;
}

static JustStmt* parse_var_decl(Parser* p, uint8_t modifiers, int line) {
    JustIdent temp_names[32];
    size_t name_count = 0;
    do {
        if (name_count >= 32) {
            error_at(p, p->current, "Too many variables in declaration (max 32).");
            break;
        }
        consume(p, TOK_IDENT, "Expected variable name.");
        temp_names[name_count++] = (JustIdent){
            .name = p->previous.start,
            .length = p->previous.length,
            .line = p->previous.line,
        };
    } while (match(p, TOK_COMMA));

    consume(p, TOK_EQUAL, "Expected '=' in variable declaration.");

    JustExpr* temp_vals[32];
    size_t value_count = 0;
    do {
        if (value_count >= 32) {
            error_at(p, p->current, "Too many initializer expressions (max 32).");
            break;
        }
        temp_vals[value_count++] = parse_expression(p);
    } while (match(p, TOK_COMMA));

    (void)match(p, TOK_SEMICOLON);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_VAR_DECL;
    stmt->line = line;
    stmt->as.var_decl.modifiers = modifiers;
    stmt->as.var_decl.name_count = name_count;
    stmt->as.var_decl.names = (JustIdent*)just_arena_alloc(p->arena, sizeof(JustIdent) * name_count);
    memcpy(stmt->as.var_decl.names, temp_names, sizeof(JustIdent) * name_count);

    stmt->as.var_decl.value_count = value_count;
    stmt->as.var_decl.values = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*) * value_count);
    memcpy(stmt->as.var_decl.values, temp_vals, sizeof(JustExpr*) * value_count);
    return stmt;
}

static JustStmt* parse_if_stmt(Parser* p, int line) {
    consume(p, TOK_LPAREN, "Expected '(' after 'if'.");
    JustExpr* cond = parse_expression(p);
    consume(p, TOK_RPAREN, "Expected ')' after if condition.");
    consume(p, TOK_LBRACE, "Expected '{' before if body.");
    JustStmt* then_branch = parse_block(p);

    JustStmt* else_branch = nullptr;
    if (match(p, TOK_ELSE)) {
        if (match(p, TOK_IF)) {
            else_branch = parse_if_stmt(p, p->previous.line);
        } else {
            consume(p, TOK_LBRACE, "Expected '{' before else body.");
            else_branch = parse_block(p);
        }
    }

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_IF;
    stmt->line = line;
    stmt->as.if_stmt.condition = cond;
    stmt->as.if_stmt.then_branch = then_branch;
    stmt->as.if_stmt.else_branch = else_branch;
    return stmt;
}

static JustStmt* parse_while_stmt(Parser* p, int line) {
    consume(p, TOK_LPAREN, "Expected '(' after 'while'.");
    JustExpr* cond = parse_expression(p);
    consume(p, TOK_RPAREN, "Expected ')' after while condition.");
    consume(p, TOK_LBRACE, "Expected '{' before while body.");
    JustStmt* body = parse_block(p);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_WHILE;
    stmt->line = line;
    stmt->as.while_stmt.condition = cond;
    stmt->as.while_stmt.body = body;
    return stmt;
}

static JustStmt* parse_do_while_stmt(Parser* p, int line) {
    consume(p, TOK_LBRACE, "Expected '{' after 'do'.");
    JustStmt* body = parse_block(p);
    consume(p, TOK_WHILE, "Expected 'while' after do block.");
    consume(p, TOK_LPAREN, "Expected '(' after 'while'.");
    JustExpr* cond = parse_expression(p);
    consume(p, TOK_RPAREN, "Expected ')' after do-while condition.");
    (void)match(p, TOK_SEMICOLON);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_DO_WHILE;
    stmt->line = line;
    stmt->as.do_while_stmt.body = body;
    stmt->as.do_while_stmt.condition = cond;
    return stmt;
}

static JustStmt* parse_for_stmt(Parser* p, int line) {
    consume(p, TOK_LPAREN, "Expected '(' after 'for'.");

    // Detect `for (k, v in iter)` vs C-style `for (init; cond; inc)`.
    if (check(p, TOK_IDENT) && (check_next(p, TOK_IN) || check_next(p, TOK_COMMA))) {
        JustIdent temp_vars[16];
        size_t var_count = 0;
        do {
            if (var_count >= 16) {
                error_at(p, p->current, "Too many loop variables in for-in (max 16).");
                break;
            }
            consume(p, TOK_IDENT, "Expected loop variable name.");
            temp_vars[var_count++] = (JustIdent){
                .name = p->previous.start,
                .length = p->previous.length,
                .line = p->previous.line,
            };
        } while (match(p, TOK_COMMA));

        consume(p, TOK_IN, "Expected 'in' in for-in loop.");
        JustExpr* iter = parse_expression(p);
        consume(p, TOK_RPAREN, "Expected ')' after for-in iterator.");
        consume(p, TOK_LBRACE, "Expected '{' before for-in body.");
        JustStmt* body = parse_block(p);

        JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
        stmt->kind = STMT_FOR_IN;
        stmt->line = line;
        stmt->as.for_in_stmt.var_count = var_count;
        stmt->as.for_in_stmt.vars = (JustIdent*)just_arena_alloc(p->arena, sizeof(JustIdent) * var_count);
        memcpy(stmt->as.for_in_stmt.vars, temp_vars, sizeof(JustIdent) * var_count);
        stmt->as.for_in_stmt.iterator = iter;
        stmt->as.for_in_stmt.body = body;
        return stmt;
    }

    // C-style `for (init; cond; inc)`
    JustStmt* init = nullptr;
    if (!match(p, TOK_SEMICOLON)) {
        if (is_modifier_token(p->current.type)) {
            int init_line = p->current.line;
            uint8_t mods = parse_modifiers(p);
            init = parse_var_decl(p, mods, init_line);
        } else {
            JustExpr* init_expr = parse_expression(p);
            consume(p, TOK_SEMICOLON, "Expected ';' after for initializer.");
            init = JUST_ARENA_NEW(p->arena, JustStmt);
            init->kind = STMT_EXPR;
            init->line = init_expr != nullptr ? init_expr->line : line;
            init->as.expr = init_expr;
        }
    }

    JustExpr* cond = nullptr;
    if (!check(p, TOK_SEMICOLON)) {
        cond = parse_expression(p);
    }
    consume(p, TOK_SEMICOLON, "Expected ';' after for condition.");

    JustExpr* inc = nullptr;
    if (!check(p, TOK_RPAREN)) {
        inc = parse_expression(p);
    }
    consume(p, TOK_RPAREN, "Expected ')' after for clauses.");
    consume(p, TOK_LBRACE, "Expected '{' before for body.");
    JustStmt* body = parse_block(p);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_FOR;
    stmt->line = line;
    stmt->as.for_stmt.init = init;
    stmt->as.for_stmt.condition = cond;
    stmt->as.for_stmt.increment = inc;
    stmt->as.for_stmt.body = body;
    return stmt;
}

static JustStmt* parse_return_stmt(Parser* p, int line) {
    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_RETURN;
    stmt->line = line;

    // Bare `return` if followed by `;`, `}`, EOF, or next line.
    if (check(p, TOK_SEMICOLON) || check(p, TOK_RBRACE) ||
        check(p, TOK_EOF) || p->current.line > line) {
        (void)match(p, TOK_SEMICOLON);
        return stmt;
    }

    JustExpr* temp_vals[32];
    size_t count = 0;
    do {
        if (count >= 32) {
            error_at(p, p->current, "Too many return values (max 32).");
            break;
        }
        temp_vals[count++] = parse_expression(p);
    } while (match(p, TOK_COMMA));

    (void)match(p, TOK_SEMICOLON);
    stmt->as.return_stmt.value_count = count;
    stmt->as.return_stmt.values = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*) * count);
    memcpy(stmt->as.return_stmt.values, temp_vals, sizeof(JustExpr*) * count);
    return stmt;
}

static JustStmt* parse_statement(Parser* p) {
    if (is_modifier_token(p->current.type)) {
        int line = p->current.line;
        uint8_t mods = parse_modifiers(p);
        if (match(p, TOK_FUNCTION)) {
            return parse_function_decl(p, mods, line);
        }
        return parse_var_decl(p, mods, line);
    }

    if (check(p, TOK_FUNCTION) && check_next(p, TOK_IDENT)) {
        int line = p->current.line;
        advance(p); // consume 'function'
        return parse_function_decl(p, JUST_MOD_NONE, line);
    }

    if (check(p, TOK_IDENT) && check_next(p, TOK_COMMA)) {
        return parse_var_decl(p, JUST_MOD_NONE, p->current.line);
    }

    if (match(p, TOK_LBRACE)) {
        return parse_block(p);
    }
    if (match(p, TOK_IF)) {
        return parse_if_stmt(p, p->previous.line);
    }
    if (match(p, TOK_WHILE)) {
        return parse_while_stmt(p, p->previous.line);
    }
    if (match(p, TOK_DO)) {
        return parse_do_while_stmt(p, p->previous.line);
    }
    if (match(p, TOK_FOR)) {
        return parse_for_stmt(p, p->previous.line);
    }
    if (match(p, TOK_BREAK)) {
        int line = p->previous.line;
        (void)match(p, TOK_SEMICOLON);
        JustStmt* s = JUST_ARENA_NEW(p->arena, JustStmt);
        s->kind = STMT_BREAK;
        s->line = line;
        return s;
    }
    if (match(p, TOK_CONTINUE)) {
        int line = p->previous.line;
        (void)match(p, TOK_SEMICOLON);
        JustStmt* s = JUST_ARENA_NEW(p->arena, JustStmt);
        s->kind = STMT_CONTINUE;
        s->line = line;
        return s;
    }
    if (match(p, TOK_RETURN)) {
        return parse_return_stmt(p, p->previous.line);
    }

    JustExpr* expr = parse_expression(p);
    (void)match(p, TOK_SEMICOLON);
    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_EXPR;
    stmt->line = expr != nullptr ? expr->line : p->previous.line;
    stmt->as.expr = expr;
    return stmt;
}

JustParseResult just_parse(const char* source, JustArena* arena, JustProgram* out_program) {
    Parser p = {0};
    just_lexer_init(&p.lexer, source);
    p.arena = arena;

    out_program->head = nullptr;
    out_program->tail = nullptr;
    out_program->count = 0;

    // Prime 2-token lookahead (current + next).
    p.current = just_lexer_next(&p.lexer);
    if (p.current.type == TOK_ERROR) {
        error_at(&p, p.current, p.current.start);
        return p.result;
    }
    p.next = (p.current.type != TOK_EOF) ? just_lexer_next(&p.lexer) : p.current;

    while (!check(&p, TOK_EOF) && !p.result.had_error) {
        if (match(&p, TOK_SEMICOLON)) {
            continue;
        }
        JustStmt* stmt = parse_statement(&p);
        if (p.result.had_error || stmt == nullptr) {
            break;
        }
        if (out_program->head == nullptr) {
            out_program->head = stmt;
            out_program->tail = stmt;
        } else {
            out_program->tail->next = stmt;
            out_program->tail = stmt;
        }
        out_program->count++;
    }

    return p.result;
}
