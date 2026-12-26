#include "parser_internal.h"

#include <stdlib.h>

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

static char* unescape_slice(Parser* p, const char* raw, size_t raw_len, size_t* out_length) {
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
                case '`':  buf[j++] = '`';  break;
                case '$':  buf[j++] = '$';  break;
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

static char* unescape_string(Parser* p, JustToken token, size_t* out_length) {
    const char* raw = token.start + 1;
    size_t raw_len = token.length >= 2 ? token.length - 2 : 0;
    return unescape_slice(p, raw, raw_len, out_length);
}

JustParam* just_parse_param_list(
    Parser* p,
    bool prepend_self,
    int self_line,
    size_t* out_count,
    bool* out_is_variadic
) {
    JustParam temp[JUST_MAX_PARAMS];
    size_t count = 0;
    bool is_variadic = false;

    if (prepend_self) {
        temp[count++] = (JustParam){
            .name = { .name = "self", .length = 4, .line = self_line },
            .default_expr = nullptr,
        };
    }

    if (!just_parser_check(p, TOK_RPAREN)) {
        do {
            if (just_parser_check(p, TOK_RPAREN)) {
                break; // allow trailing comma
            }
            if (count >= JUST_MAX_PARAMS) {
                just_parser_error_at(p, p->current, "Too many function parameters (max 255).");
                break;
            }
            bool is_rest = just_parser_match(p, TOK_DOT_DOT_DOT);
            just_parser_consume(p, TOK_IDENT, is_rest ? "Expected rest parameter name after '...'." : "Expected parameter name.");
            JustIdent ident = {
                .name = p->previous.start,
                .length = p->previous.length,
                .line = p->previous.line,
            };
            for (size_t i = 0; i < count; i++) {
                if (temp[i].name.length == ident.length &&
                    memcmp(temp[i].name.name, ident.name, ident.length) == 0) {
                    just_parser_error_at(p, p->previous, "Duplicate parameter name.");
                    break;
                }
            }
            JustExpr* def_expr = nullptr;
            if (just_parser_match(p, TOK_EQUAL)) {
                if (is_rest) {
                    just_parser_error_at(p, p->previous, "Rest parameter '...name' cannot have a default value.");
                }
                def_expr = just_parse_expression(p);
            }
            temp[count++] = (JustParam){
                .name = ident,
                .default_expr = def_expr,
            };
            if (is_rest) {
                is_variadic = true;
                if (just_parser_match(p, TOK_COMMA) && !just_parser_check(p, TOK_RPAREN)) {
                    just_parser_error_at(p, p->current, "Rest parameter '...name' must be the last parameter.");
                }
                break;
            }
        } while (just_parser_match(p, TOK_COMMA));
    }

    *out_count = count;
    if (out_is_variadic != nullptr) {
        *out_is_variadic = is_variadic;
    }
    if (count == 0) {
        return nullptr;
    }
    JustParam* arr = (JustParam*)just_arena_alloc(p->arena, sizeof(JustParam) * count);
    memcpy(arr, temp, sizeof(JustParam) * count);
    return arr;
}

static JustExpr* parse_function_expr(Parser* p, int line) {
    just_parser_consume(p, TOK_LPAREN, "Expected '(' after 'function'.");
    size_t param_count = 0;
    bool is_variadic = false;
    JustParam* params = just_parse_param_list(p, false, line, &param_count, &is_variadic);
    just_parser_consume(p, TOK_RPAREN, "Expected ')' after parameters.");
    just_parser_consume(p, TOK_LBRACE, "Expected '{' before function body.");
    JustStmt* body = just_parse_block(p);

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_FUNCTION;
    expr->line = line;
    expr->as.function.name = (JustIdent){0};
    expr->as.function.params = params;
    expr->as.function.param_count = param_count;
    expr->as.function.is_variadic = is_variadic;
    expr->as.function.body = body;
    return expr;
}

static bool looks_like_arrow_lambda(const Parser* p) {
    if (p->disallow_arrow_lambda || !just_parser_check(p, TOK_LPAREN)) {
        return false;
    }
    if (p->next.type == TOK_RPAREN) {
        JustLexer probe = p->lexer;
        JustToken after = just_lexer_next(&probe);
        return after.type == TOK_ARROW;
    }
    if (p->next.type != TOK_IDENT && p->next.type != TOK_DOT_DOT_DOT) {
        return false;
    }
    JustLexer probe = p->lexer;
    if (p->next.type == TOK_IDENT) {
        JustToken t2 = just_lexer_next(&probe);
        if (t2.type == TOK_RPAREN) {
            JustToken after = just_lexer_next(&probe);
            return after.type == TOK_ARROW;
        }
        if (t2.type != TOK_COMMA && t2.type != TOK_EQUAL) {
            return false;
        }
    }
    int paren = 1;
    int brace = 0;
    int bracket = 0;
    while (true) {
        JustToken tok = just_lexer_next(&probe);
        if (tok.type == TOK_EOF || tok.type == TOK_ERROR) return false;
        if (tok.type == TOK_LPAREN) paren++;
        else if (tok.type == TOK_RPAREN) {
            paren--;
            if (paren == 0 && brace == 0 && bracket == 0) {
                JustToken after = just_lexer_next(&probe);
                return after.type == TOK_ARROW;
            }
        } else if (tok.type == TOK_LBRACE) brace++;
        else if (tok.type == TOK_RBRACE && brace > 0) brace--;
        else if (tok.type == TOK_LBRACKET) bracket++;
        else if (tok.type == TOK_RBRACKET && bracket > 0) bracket--;
    }
}

static JustExpr* parse_arrow_lambda(Parser* p, int line) {
    just_parser_consume(p, TOK_LPAREN, "Expected '(' for lambda parameters.");
    size_t param_count = 0;
    bool is_variadic = false;
    JustParam* params = just_parse_param_list(p, false, line, &param_count, &is_variadic);
    just_parser_consume(p, TOK_RPAREN, "Expected ')' after lambda parameters.");
    just_parser_consume(p, TOK_ARROW, "Expected '=>' after lambda parameters.");

    JustStmt* body = nullptr;
    if (just_parser_match(p, TOK_LBRACE)) {
        body = just_parse_block(p);
    } else {
        JustExpr* ret_expr = just_parse_expression(p);
        JustStmt* ret = JUST_ARENA_NEW(p->arena, JustStmt);
        ret->kind = STMT_RETURN;
        ret->line = ret_expr != nullptr ? ret_expr->line : line;
        ret->as.return_stmt.value_count = 1;
        ret->as.return_stmt.values = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*));
        ret->as.return_stmt.values[0] = ret_expr;

        body = JUST_ARENA_NEW(p->arena, JustStmt);
        body->kind = STMT_BLOCK;
        body->line = line;
        body->as.block.head = ret;
        body->as.block.count = 1;
    }

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_FUNCTION;
    expr->line = line;
    expr->as.function.name = (JustIdent){0};
    expr->as.function.params = params;
    expr->as.function.param_count = param_count;
    expr->as.function.is_variadic = is_variadic;
    expr->as.function.body = body;
    return expr;
}

static JustExpr* parse_match_expr(Parser* p, int line) {
    just_parser_consume(p, TOK_LPAREN, "Expected '(' after 'match'.");
    JustExpr* subject = just_parse_expression(p);
    just_parser_consume(p, TOK_RPAREN, "Expected ')' after match subject.");
    just_parser_consume(p, TOK_LBRACE, "Expected '{' before match arms.");

    JustMatchArm temp_arms[128];
    size_t arm_count = 0;

    while (!just_parser_check(p, TOK_RBRACE) && !just_parser_check(p, TOK_EOF) && !p->result.had_error) {
        if (arm_count >= 128) {
            just_parser_error_at(p, p->current, "Too many arms in match expression (max 128).");
            break;
        }
        JustMatchArm arm = {0};
        arm.line = p->current.line;

        if (just_parser_check(p, TOK_IDENT) && p->current.length == 1 && p->current.start[0] == '_') {
            just_parser_advance(p);
            arm.is_wildcard = true;
        } else {
            JustExpr* temp_pats[32];
            size_t pat_count = 0;
            bool prev_disallow = p->disallow_arrow_lambda;
            p->disallow_arrow_lambda = true;
            do {
                if (pat_count >= 32) {
                    just_parser_error_at(p, p->current, "Too many patterns in single match arm (max 32).");
                    break;
                }
                temp_pats[pat_count++] = just_parse_expression(p);
            } while (just_parser_match(p, TOK_COMMA));
            p->disallow_arrow_lambda = prev_disallow;

            arm.pattern_count = pat_count;
            arm.patterns = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*) * pat_count);
            memcpy(arm.patterns, temp_pats, sizeof(JustExpr*) * pat_count);
        }

        just_parser_consume(p, TOK_ARROW, "Expected '=>' after match pattern.");
        if (just_parser_match(p, TOK_LBRACE)) {
            arm.body_block = just_parse_block(p);
        } else {
            arm.body_expr = just_parse_expression(p);
        }

        // Optional trailing comma or semicolon between arms.
        (void)just_parser_match(p, TOK_COMMA);
        (void)just_parser_match(p, TOK_SEMICOLON);
        temp_arms[arm_count++] = arm;
    }

    just_parser_consume(p, TOK_RBRACE, "Expected '}' after match arms.");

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

JustExpr* just_parse_make_string_expr(Parser* p, const char* chars, size_t length, int line) {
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

static JustExpr* make_binary(Parser* p, JustToken op, JustExpr* left, JustExpr* right) {
    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_BINARY;
    expr->line = op.line;
    expr->as.binary.op = op.type;
    expr->as.binary.left = left;
    expr->as.binary.right = right;
    return expr;
}

static JustExpr* parse_template_expr(Parser* p, JustToken head_tok) {
    // head_tok is "`text ${" -> strip leading '`' (1) and trailing "${" (2)
    size_t head_raw_len = head_tok.length >= 3 ? head_tok.length - 3 : 0;
    size_t head_len = 0;
    char* head_str = unescape_slice(p, head_tok.start + 1, head_raw_len, &head_len);
    JustExpr* acc = just_parse_make_string_expr(p, head_str, head_len, head_tok.line);

    while (!p->result.had_error) {
        JustExpr* interp = just_parse_expression(p);
        JustToken concat_op = {
            .type = TOK_DOT_DOT,
            .start = "..",
            .length = 2,
            .line = interp != nullptr ? interp->line : head_tok.line,
            .column = 1,
        };
        acc = make_binary(p, concat_op, acc, interp);

        if (just_parser_match(p, TOK_TEMPLATE_MIDDLE)) {
            JustToken mid_tok = p->previous;
            // mid_tok is "}text ${" -> strip leading '}' (1) and trailing "${" (2)
            size_t mid_raw_len = mid_tok.length >= 3 ? mid_tok.length - 3 : 0;
            size_t mid_len = 0;
            char* mid_str = unescape_slice(p, mid_tok.start + 1, mid_raw_len, &mid_len);
            if (mid_len > 0) {
                JustExpr* mid_expr = just_parse_make_string_expr(p, mid_str, mid_len, mid_tok.line);
                concat_op.line = mid_tok.line;
                acc = make_binary(p, concat_op, acc, mid_expr);
            }
            continue;
        }

        just_parser_consume(p, TOK_TEMPLATE_TAIL, "Expected '}' to close template interpolation.");
        JustToken tail_tok = p->previous;
        // tail_tok is "}text`" -> strip leading '}' (1) and trailing '`' (1)
        size_t tail_raw_len = tail_tok.length >= 2 ? tail_tok.length - 2 : 0;
        size_t tail_len = 0;
        char* tail_str = unescape_slice(p, tail_tok.start + 1, tail_raw_len, &tail_len);
        if (tail_len > 0) {
            JustExpr* tail_expr = just_parse_make_string_expr(p, tail_str, tail_len, tail_tok.line);
            concat_op.line = tail_tok.line;
            acc = make_binary(p, concat_op, acc, tail_expr);
        }
        break;
    }

    return acc;
}

static JustExpr* parse_table_literal(Parser* p, int line) {
    JustTableField temp[256];
    size_t count = 0;
    size_t seq_index = 0;
    bool has_spread = false;

    while (!just_parser_check(p, TOK_RBRACE) && !just_parser_check(p, TOK_EOF) && !p->result.had_error) {
        if (count >= 256) {
            just_parser_error_at(p, p->current, "Too many fields in table literal (max 256).");
            break;
        }
        JustExpr* key = nullptr;
        JustExpr* val = nullptr;
        bool is_spread = false;

        if (just_parser_match(p, TOK_DOT_DOT_DOT)) {
            is_spread = true;
            has_spread = true;
            val = just_parse_expression(p);
        } else if (just_parser_match(p, TOK_LBRACKET)) {
            key = just_parse_expression(p);
            just_parser_consume(p, TOK_RBRACKET, "Expected ']' after computed table key.");
            just_parser_consume(p, TOK_COLON, "Expected ':' after computed table key.");
            val = just_parse_expression(p);
        } else if (just_parser_check(p, TOK_IDENT) && just_parser_check_next(p, TOK_COLON)) {
            JustToken k = p->current;
            just_parser_advance(p); // ident
            just_parser_advance(p); // ':'
            key = just_parse_make_string_expr(p, k.start, k.length, k.line);
            val = just_parse_expression(p);
        } else {
            // Sequential array-style entry inside { ... }
            key = make_number_expr(p, (double)(seq_index++), p->current.line);
            val = just_parse_expression(p);
        }

        temp[count++] = (JustTableField){ .key = key, .value = val, .is_spread = is_spread };
        if (!just_parser_match(p, TOK_COMMA)) {
            break;
        }
    }

    just_parser_consume(p, TOK_RBRACE, "Expected '}' after table literal.");

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_TABLE_LITERAL;
    expr->line = line;
    expr->as.table_lit.field_count = count;
    expr->as.table_lit.is_array = false;
    expr->as.table_lit.has_spread = has_spread;
    if (count > 0) {
        expr->as.table_lit.fields = (JustTableField*)just_arena_alloc(p->arena, sizeof(JustTableField) * count);
        memcpy(expr->as.table_lit.fields, temp, sizeof(JustTableField) * count);
    }
    return expr;
}

static JustExpr* parse_array_literal(Parser* p, int line) {
    JustTableField temp[256];
    size_t count = 0;
    bool has_spread = false;

    while (!just_parser_check(p, TOK_RBRACKET) && !just_parser_check(p, TOK_EOF) && !p->result.had_error) {
        if (count >= 256) {
            just_parser_error_at(p, p->current, "Too many elements in array literal (max 256).");
            break;
        }
        bool is_spread = just_parser_match(p, TOK_DOT_DOT_DOT);
        if (is_spread) {
            has_spread = true;
        }
        JustExpr* key = is_spread ? nullptr : make_number_expr(p, (double)count, p->current.line);
        JustExpr* val = just_parse_expression(p);
        temp[count++] = (JustTableField){ .key = key, .value = val, .is_spread = is_spread };
        if (!just_parser_match(p, TOK_COMMA)) {
            break;
        }
    }

    just_parser_consume(p, TOK_RBRACKET, "Expected ']' after array literal.");

    JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
    expr->kind = EXPR_TABLE_LITERAL;
    expr->line = line;
    expr->as.table_lit.field_count = count;
    expr->as.table_lit.is_array = true;
    expr->as.table_lit.has_spread = has_spread;
    if (count > 0) {
        expr->as.table_lit.fields = (JustTableField*)just_arena_alloc(p->arena, sizeof(JustTableField) * count);
        memcpy(expr->as.table_lit.fields, temp, sizeof(JustTableField) * count);
    }
    return expr;
}

static JustExpr* parse_primary(Parser* p) {
    if (just_parser_match(p, TOK_NIL)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_NIL;
        expr->line = p->previous.line;
        return expr;
    }
    if (just_parser_match(p, TOK_TRUE) || just_parser_match(p, TOK_FALSE)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_BOOL;
        expr->line = p->previous.line;
        expr->as.boolean = (p->previous.type == TOK_TRUE);
        return expr;
    }
    if (just_parser_match(p, TOK_NUMBER)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_NUMBER;
        expr->line = p->previous.line;
        expr->as.number = parse_number_token(p->previous);
        return expr;
    }
    if (just_parser_match(p, TOK_STRING) || just_parser_match(p, TOK_TEMPLATE_STRING)) {
        JustExpr* expr = JUST_ARENA_NEW(p->arena, JustExpr);
        expr->kind = EXPR_STRING;
        expr->line = p->previous.line;
        size_t len = 0;
        expr->as.string.chars = unescape_string(p, p->previous, &len);
        expr->as.string.length = len;
        return expr;
    }
    if (just_parser_match(p, TOK_TEMPLATE_HEAD)) {
        return parse_template_expr(p, p->previous);
    }
    if (just_parser_match(p, TOK_IDENT)) {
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
    if (just_parser_match(p, TOK_FUNCTION)) {
        return parse_function_expr(p, p->previous.line);
    }
    if (just_parser_match(p, TOK_MATCH)) {
        return parse_match_expr(p, p->previous.line);
    }
    if (just_parser_match(p, TOK_LBRACE)) {
        return parse_table_literal(p, p->previous.line);
    }
    if (just_parser_match(p, TOK_LBRACKET)) {
        return parse_array_literal(p, p->previous.line);
    }
    if (looks_like_arrow_lambda(p)) {
        return parse_arrow_lambda(p, p->current.line);
    }
    if (just_parser_match(p, TOK_LPAREN)) {
        JustExpr* inner = just_parse_expression(p);
        just_parser_consume(p, TOK_RPAREN, "Expected ')' after expression.");
        return inner;
    }

    just_parser_error_at(p, p->current, "Expected expression.");
    return nullptr;
}

static bool looks_like_method_call(const Parser* p) {
    if (!just_parser_check(p, TOK_COLON) || !just_parser_check_next(p, TOK_IDENT)) {
        return false;
    }
    JustLexer probe = p->lexer;
    JustToken t2 = just_lexer_next(&probe);
    if (t2.type != TOK_LPAREN) {
        return false;
    }
    if (p->ternary_then_depth == 0) {
        return true;
    }
    // Inside a ternary `then` branch (e.g. `cond ? a : foo()` vs `cond ? a:foo() : bar()`):
    // skip balanced `(...)` and check whether another `:` still follows at depth 0.
    int paren = 1;
    int brace = 0;
    int bracket = 0;
    while (true) {
        JustToken tok = just_lexer_next(&probe);
        if (tok.type == TOK_EOF) return false;
        if (tok.type == TOK_LPAREN) paren++;
        else if (tok.type == TOK_RPAREN) {
            paren--;
            if (paren == 0 && brace == 0 && bracket == 0) break;
        } else if (tok.type == TOK_LBRACE) brace++;
        else if (tok.type == TOK_RBRACE && brace > 0) brace--;
        else if (tok.type == TOK_LBRACKET) bracket++;
        else if (tok.type == TOK_RBRACKET && bracket > 0) bracket--;
    }
    int depth = 0;
    while (true) {
        JustToken tok = just_lexer_next(&probe);
        if (tok.type == TOK_EOF) return false;
        if (tok.type == TOK_LPAREN || tok.type == TOK_LBRACE || tok.type == TOK_LBRACKET) {
            depth++;
        } else if (tok.type == TOK_RPAREN || tok.type == TOK_RBRACE || tok.type == TOK_RBRACKET) {
            if (depth == 0) return false;
            depth--;
        } else if (depth == 0) {
            if (tok.type == TOK_COLON) return true;
            if (tok.type == TOK_SEMICOLON || tok.type == TOK_COMMA || tok.type == TOK_ARROW) {
                return false;
            }
        }
    }
}

static JustCallArg* parse_call_args(Parser* p, size_t* out_count) {
    JustCallArg temp_args[JUST_MAX_ARGS];
    size_t arg_count = 0;
    bool seen_named = false;

    if (!just_parser_check(p, TOK_RPAREN)) {
        do {
            if (just_parser_check(p, TOK_RPAREN)) {
                break; // allow trailing comma
            }
            if (arg_count >= JUST_MAX_ARGS) {
                just_parser_error_at(p, p->current, "Too many arguments in call (max 255).");
                break;
            }
            if (just_parser_match(p, TOK_DOT_DOT_DOT)) {
                if (seen_named) {
                    just_parser_error_at(p, p->previous, "Spread argument cannot follow a named argument.");
                }
                JustExpr* val = just_parse_expression(p);
                temp_args[arg_count++] = (JustCallArg){
                    .name = {0},
                    .value = val,
                    .is_named = false,
                    .is_spread = true,
                };
            } else if (just_parser_check(p, TOK_IDENT) && just_parser_check_next(p, TOK_EQUAL)) {
                seen_named = true;
                just_parser_advance(p); // ident
                JustIdent arg_name = {
                    .name = p->previous.start,
                    .length = p->previous.length,
                    .line = p->previous.line,
                };
                for (size_t i = 0; i < arg_count; i++) {
                    if (temp_args[i].is_named &&
                        temp_args[i].name.length == arg_name.length &&
                        memcmp(temp_args[i].name.name, arg_name.name, arg_name.length) == 0) {
                        just_parser_error_at(p, p->previous, "Duplicate named argument.");
                        break;
                    }
                }
                just_parser_consume(p, TOK_EQUAL, "Expected '=' after named argument name.");
                JustExpr* val = just_parse_expression(p);
                temp_args[arg_count++] = (JustCallArg){
                    .name = arg_name,
                    .value = val,
                    .is_named = true,
                    .is_spread = false,
                };
            } else {
                if (seen_named) {
                    just_parser_error_at(p, p->current, "Positional argument cannot follow a named argument.");
                }
                JustExpr* val = just_parse_expression(p);
                temp_args[arg_count++] = (JustCallArg){
                    .name = {0},
                    .value = val,
                    .is_named = false,
                    .is_spread = false,
                };
            }
        } while (just_parser_match(p, TOK_COMMA));
    }

    *out_count = arg_count;
    if (arg_count == 0) {
        return nullptr;
    }
    JustCallArg* arr = (JustCallArg*)just_arena_alloc(p->arena, sizeof(JustCallArg) * arg_count);
    memcpy(arr, temp_args, sizeof(JustCallArg) * arg_count);
    return arr;
}

static JustExpr* parse_call(Parser* p) {
    JustExpr* expr = parse_primary(p);
    while (p->tolerant ? !p->stmt_errored : !p->result.had_error) {
        if (just_parser_match(p, TOK_LPAREN)) {
            int line = p->previous.line;
            size_t arg_count = 0;
            JustCallArg* args = parse_call_args(p, &arg_count);
            just_parser_consume(p, TOK_RPAREN, "Expected ')' after arguments.");

            JustExpr* call = JUST_ARENA_NEW(p->arena, JustExpr);
            call->kind = EXPR_CALL;
            call->line = line;
            call->as.call.callee = expr;
            call->as.call.args = args;
            call->as.call.arg_count = arg_count;
            call->as.call.is_method = false;
            call->as.call.is_optional = false;
            call->as.call.method_name = (JustIdent){0};
            expr = call;
        } else if (looks_like_method_call(p)) {
            just_parser_advance(p); // ':'
            int line = p->previous.line;
            just_parser_consume(p, TOK_IDENT, "Expected method name after ':'.");
            JustIdent method_name = {
                .name = p->previous.start,
                .length = p->previous.length,
                .line = p->previous.line,
            };
            just_parser_consume(p, TOK_LPAREN, "Expected '(' after method name.");
            size_t arg_count = 0;
            JustCallArg* args = parse_call_args(p, &arg_count);
            just_parser_consume(p, TOK_RPAREN, "Expected ')' after method arguments.");

            JustExpr* call = JUST_ARENA_NEW(p->arena, JustExpr);
            call->kind = EXPR_CALL;
            call->line = line;
            call->as.call.callee = expr;
            call->as.call.args = args;
            call->as.call.arg_count = arg_count;
            call->as.call.is_method = true;
            call->as.call.is_optional = false;
            call->as.call.method_name = method_name;
            expr = call;
        } else if (p->tolerant && p->ternary_then_depth == 0 && just_parser_match(p, TOK_COLON)) {
            int line = p->previous.line;
            int col = p->previous.column;
            just_parser_error_at(p, p->current, "Expected method name after ':'.");
            JustExpr* inc = JUST_ARENA_NEW(p->arena, JustExpr);
            inc->kind = EXPR_INCOMPLETE_MEMBER;
            inc->line = line;
            inc->as.incomplete_member.object = expr;
            inc->as.incomplete_member.is_colon = true;
            inc->as.incomplete_member.column = col;
            return inc;
        } else if (just_parser_match(p, TOK_QUESTION_DOT)) {
            int line = p->previous.line;
            int col = p->previous.column;
            if (just_parser_match(p, TOK_LBRACKET)) {
                JustExpr* key = just_parse_expression(p);
                just_parser_consume(p, TOK_RBRACKET, "Expected ']' after optional index expression.");
                JustExpr* idx = JUST_ARENA_NEW(p->arena, JustExpr);
                idx->kind = EXPR_INDEX;
                idx->line = line;
                idx->as.index_expr.object = expr;
                idx->as.index_expr.key = key;
                idx->as.index_expr.is_optional = true;
                expr = idx;
            } else if (just_parser_match(p, TOK_LPAREN)) {
                size_t arg_count = 0;
                JustCallArg* args = parse_call_args(p, &arg_count);
                just_parser_consume(p, TOK_RPAREN, "Expected ')' after optional call arguments.");
                JustExpr* call = JUST_ARENA_NEW(p->arena, JustExpr);
                call->kind = EXPR_CALL;
                call->line = line;
                call->as.call.callee = expr;
                call->as.call.args = args;
                call->as.call.arg_count = arg_count;
                call->as.call.is_method = false;
                call->as.call.is_optional = true;
                call->as.call.method_name = (JustIdent){0};
                expr = call;
            } else if (p->tolerant && (!just_parser_check(p, TOK_IDENT) || p->current.line > line)) {
                just_parser_error_at(p, p->current, "Expected property name after '?.'.");
                JustExpr* inc = JUST_ARENA_NEW(p->arena, JustExpr);
                inc->kind = EXPR_INCOMPLETE_MEMBER;
                inc->line = line;
                inc->as.incomplete_member.object = expr;
                inc->as.incomplete_member.is_colon = false;
                inc->as.incomplete_member.column = col;
                return inc;
            } else {
                just_parser_consume(p, TOK_IDENT, "Expected property name, '[', or '(' after '?.'.");
                JustExpr* key = just_parse_make_string_expr(p, p->previous.start, p->previous.length, p->previous.line);
                JustExpr* idx = JUST_ARENA_NEW(p->arena, JustExpr);
                idx->kind = EXPR_INDEX;
                idx->line = line;
                idx->as.index_expr.object = expr;
                idx->as.index_expr.key = key;
                idx->as.index_expr.is_optional = true;
                expr = idx;
            }
        } else if (just_parser_match(p, TOK_DOT)) {
            int line = p->previous.line;
            int col = p->previous.column;
            if (p->tolerant && (!just_parser_check(p, TOK_IDENT) || p->current.line > line)) {
                just_parser_error_at(p, p->current, "Expected property name after '.'.");
                JustExpr* inc = JUST_ARENA_NEW(p->arena, JustExpr);
                inc->kind = EXPR_INCOMPLETE_MEMBER;
                inc->line = line;
                inc->as.incomplete_member.object = expr;
                inc->as.incomplete_member.is_colon = false;
                inc->as.incomplete_member.column = col;
                return inc;
            }
            just_parser_consume(p, TOK_IDENT, "Expected property name after '.'.");
            JustExpr* key = just_parse_make_string_expr(p, p->previous.start, p->previous.length, p->previous.line);
            JustExpr* idx = JUST_ARENA_NEW(p->arena, JustExpr);
            idx->kind = EXPR_INDEX;
            idx->line = line;
            idx->as.index_expr.object = expr;
            idx->as.index_expr.key = key;
            idx->as.index_expr.is_optional = false;
            expr = idx;
        } else if (just_parser_match(p, TOK_LBRACKET)) {
            int line = p->previous.line;
            JustExpr* key = just_parse_expression(p);
            just_parser_consume(p, TOK_RBRACKET, "Expected ']' after index expression.");
            JustExpr* idx = JUST_ARENA_NEW(p->arena, JustExpr);
            idx->kind = EXPR_INDEX;
            idx->line = line;
            idx->as.index_expr.object = expr;
            idx->as.index_expr.key = key;
            idx->as.index_expr.is_optional = false;
            expr = idx;
        } else {
            break;
        }
    }
    return expr;
}

static JustExpr* parse_unary(Parser* p) {
    if (just_parser_match(p, TOK_MINUS) || just_parser_match(p, TOK_BANG) || just_parser_match(p, TOK_TILDE) || just_parser_match(p, TOK_HASH)) {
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

static JustExpr* parse_factor(Parser* p) {
    JustExpr* expr = parse_unary(p);
    while (just_parser_match(p, TOK_STAR) || just_parser_match(p, TOK_SLASH) || just_parser_match(p, TOK_PERCENT)) {
        JustToken op = p->previous;
        JustExpr* right = parse_unary(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_term(Parser* p) {
    JustExpr* expr = parse_factor(p);
    while (just_parser_match(p, TOK_PLUS) || just_parser_match(p, TOK_MINUS)) {
        JustToken op = p->previous;
        JustExpr* right = parse_factor(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_concat(Parser* p) {
    JustExpr* expr = parse_term(p);
    while (just_parser_match(p, TOK_DOT_DOT)) {
        JustToken op = p->previous;
        JustExpr* right = parse_term(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_shift(Parser* p) {
    JustExpr* expr = parse_concat(p);
    while (just_parser_match(p, TOK_LESS_LESS) || just_parser_match(p, TOK_GREATER_GREATER)) {
        JustToken op = p->previous;
        JustExpr* right = parse_concat(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_comparison(Parser* p) {
    JustExpr* expr = parse_shift(p);
    while (just_parser_match(p, TOK_LESS) || just_parser_match(p, TOK_LESS_EQUAL) ||
           just_parser_match(p, TOK_GREATER) || just_parser_match(p, TOK_GREATER_EQUAL)) {
        JustToken op = p->previous;
        JustExpr* right = parse_shift(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_equality(Parser* p) {
    JustExpr* expr = parse_comparison(p);
    while (just_parser_match(p, TOK_EQUAL_EQUAL) || just_parser_match(p, TOK_BANG_EQUAL)) {
        JustToken op = p->previous;
        JustExpr* right = parse_comparison(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_bit_and(Parser* p) {
    JustExpr* expr = parse_equality(p);
    while (just_parser_match(p, TOK_AMP)) {
        JustToken op = p->previous;
        JustExpr* right = parse_equality(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_bit_xor(Parser* p) {
    JustExpr* expr = parse_bit_and(p);
    while (just_parser_match(p, TOK_CARET)) {
        JustToken op = p->previous;
        JustExpr* right = parse_bit_and(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_bit_or(Parser* p) {
    JustExpr* expr = parse_bit_xor(p);
    while (just_parser_match(p, TOK_PIPE)) {
        JustToken op = p->previous;
        JustExpr* right = parse_bit_xor(p);
        expr = make_binary(p, op, expr, right);
    }
    return expr;
}

static JustExpr* parse_logical_and(Parser* p) {
    JustExpr* expr = parse_bit_or(p);
    while (just_parser_match(p, TOK_AMP_AMP)) {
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
    while (just_parser_match(p, TOK_PIPE_PIPE)) {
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

static JustExpr* parse_nullish(Parser* p) {
    JustExpr* expr = parse_logical_or(p);
    while (just_parser_match(p, TOK_QUESTION_QUESTION)) {
        JustToken op = p->previous;
        JustExpr* right = parse_logical_or(p);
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
    JustExpr* expr = parse_nullish(p);
    if (just_parser_match(p, TOK_QUESTION)) {
        JustToken q = p->previous;
        p->ternary_then_depth++;
        JustExpr* then_branch = just_parse_expression(p);
        p->ternary_then_depth--;
        just_parser_consume(p, TOK_COLON, "Expected ':' in ternary expression.");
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
    if (just_parser_is_assignment_op(p->current.type)) {
        JustToken op = p->current;
        just_parser_advance(p);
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
            if (expr->as.index_expr.is_optional) {
                just_parser_error_at(p, op, "Cannot assign through optional chaining '?.'.");
                return nullptr;
            }
            JustExpr* set_idx = JUST_ARENA_NEW(p->arena, JustExpr);
            set_idx->kind = EXPR_SET_INDEX;
            set_idx->line = op.line;
            set_idx->as.set_index.op = op.type;
            set_idx->as.set_index.object = expr->as.index_expr.object;
            set_idx->as.set_index.key = expr->as.index_expr.key;
            set_idx->as.set_index.value = value;
            return set_idx;
        }
        just_parser_error_at(p, op, "Invalid assignment target.");
        return nullptr;
    }
    return expr;
}

JustExpr* just_parse_expression(Parser* p) {
    return parse_assignment(p);
}

