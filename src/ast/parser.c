#include "parser_internal.h"

#include <stdlib.h>

void just_parser_error_at(Parser* p, JustToken token, const char* message) {
    p->stmt_errored = true;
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

static bool is_sync_token(JustTokenType type) {
    switch (type) {
        case TOK_FUNCTION:
        case TOK_PUBLIC:
        case TOK_CONST:
        case TOK_READONLY:
        case TOK_ENUM:
        case TOK_IF:
        case TOK_WHILE:
        case TOK_DO:
        case TOK_FOR:
        case TOK_RETURN:
        case TOK_BREAK:
        case TOK_CONTINUE:
        case TOK_RBRACE:
        case TOK_SEMICOLON:
        case TOK_EOF:
            return true;
        default:
            return false;
    }
}

static void parser_synchronize(Parser* p, int err_line) {
    while (!just_parser_check(p, TOK_EOF)) {
        if (just_parser_check(p, TOK_SEMICOLON)) {
            just_parser_advance(p);
            return;
        }
        if (p->current.line > err_line || is_sync_token(p->current.type)) {
            return;
        }
        just_parser_advance(p);
    }
}

void just_parser_advance(Parser* p) {
    p->previous = p->current;
    p->current = p->next;
    if (p->current.type == TOK_ERROR) {
        just_parser_error_at(p, p->current, p->current.start);
    }
    if (p->next.type != TOK_EOF) {
        p->next = just_lexer_next(&p->lexer);
    }
}


JustStmt* just_parse_block(Parser* p) {
    int line = p->previous.line;
    JustStmt* block = JUST_ARENA_NEW(p->arena, JustStmt);
    block->kind = STMT_BLOCK;
    block->line = line;

    JustStmt* tail = nullptr;
    while (!just_parser_check(p, TOK_RBRACE) && !just_parser_check(p, TOK_EOF) &&
           (p->tolerant || !p->result.had_error)) {
        if (just_parser_match(p, TOK_SEMICOLON)) {
            continue;
        }
        p->stmt_errored = false;
        int start_line = p->current.line;
        const char* start_ptr = p->current.start;
        JustStmt* s = just_parse_statement(p);
        if (s != nullptr) {
            if (block->as.block.head == nullptr) {
                block->as.block.head = s;
                tail = s;
            } else {
                tail->next = s;
                tail = s;
            }
            block->as.block.count++;
        }
        if (!p->tolerant && (p->result.had_error || s == nullptr)) {
            break;
        }
        if (p->tolerant && (p->stmt_errored || s == nullptr)) {
            if (p->current.start == start_ptr && !just_parser_check(p, TOK_EOF)) {
                just_parser_advance(p);
            }
            parser_synchronize(p, start_line);
        }
    }
    just_parser_consume(p, TOK_RBRACE, "Expected '}' after block.");
    return block;
}

static uint8_t parse_modifiers(Parser* p) {
    uint8_t mods = JUST_MOD_NONE;
    while (just_parser_is_modifier_token(p->current.type)) {
        JustToken tok = p->current;
        just_parser_advance(p);
        uint8_t bit = JUST_MOD_NONE;
        switch (tok.type) {
            case TOK_PUBLIC:   bit = JUST_MOD_PUBLIC; break;
            case TOK_CONST:    bit = JUST_MOD_CONST; break;
            case TOK_READONLY: bit = JUST_MOD_READONLY; break;
            default: break;
        }
        if ((mods & bit) != 0) {
            just_parser_error_at(p, tok, "Duplicate modifier.");
            return mods;
        }
        mods |= bit;
    }
    return mods;
}

static JustStmt* parse_function_decl(Parser* p, uint8_t modifiers, int line) {
    if ((modifiers & JUST_MOD_READONLY) != 0) {
        just_parser_error_at(p, p->previous, "'readonly' cannot be applied to functions; use 'const' instead.");
    }
    just_parser_consume(p, TOK_IDENT, "Expected function name.");
    JustIdent name = {
        .name = p->previous.start,
        .length = p->previous.length,
        .line = p->previous.line,
    };

    if (just_parser_check(p, TOK_DOT) || just_parser_check(p, TOK_COLON)) {
        if (modifiers != JUST_MOD_NONE) {
            just_parser_error_at(p, p->current, "Modifiers cannot be applied to table/method function declarations.");
        }
        JustExpr* target = JUST_ARENA_NEW(p->arena, JustExpr);
        target->kind = EXPR_IDENT;
        target->line = name.line;
        target->as.ident = name;

        JustIdent final_ident = name;
        JustExpr* final_key = nullptr;
        bool is_method = false;

        while (just_parser_check(p, TOK_DOT) || just_parser_check(p, TOK_COLON)) {
            bool is_colon = just_parser_match(p, TOK_COLON);
            if (!is_colon) {
                just_parser_advance(p); // '.'
            }
            just_parser_consume(p, TOK_IDENT, is_colon ? "Expected method name after ':'." : "Expected property name after '.'.");
            JustIdent seg = {
                .name = p->previous.start,
                .length = p->previous.length,
                .line = p->previous.line,
            };
            JustExpr* seg_key = just_parse_make_string_expr(p, seg.name, seg.length, seg.line);

            if (is_colon && (just_parser_check(p, TOK_DOT) || just_parser_check(p, TOK_COLON))) {
                just_parser_error_at(p, p->current, "Method ':' must be the final segment of function name.");
                break;
            }

            if (just_parser_check(p, TOK_DOT) || just_parser_check(p, TOK_COLON)) {
                JustExpr* idx = JUST_ARENA_NEW(p->arena, JustExpr);
                idx->kind = EXPR_INDEX;
                idx->line = seg.line;
                idx->as.index_expr.object = target;
                idx->as.index_expr.key = seg_key;
                target = idx;
            } else {
                final_ident = seg;
                final_key = seg_key;
                is_method = is_colon;
                break;
            }
        }

        just_parser_consume(p, TOK_LPAREN, "Expected '(' after function name.");
        size_t param_count = 0;
        bool is_variadic = false;
        JustParam* params = just_parse_param_list(p, is_method, line, &param_count, &is_variadic);
        just_parser_consume(p, TOK_RPAREN, "Expected ')' after parameters.");
        just_parser_consume(p, TOK_LBRACE, "Expected '{' before function body.");
        JustStmt* body = just_parse_block(p);

        JustExpr* fn_expr = JUST_ARENA_NEW(p->arena, JustExpr);
        fn_expr->kind = EXPR_FUNCTION;
        fn_expr->line = line;
        fn_expr->as.function.name = final_ident;
        fn_expr->as.function.params = params;
        fn_expr->as.function.param_count = param_count;
        fn_expr->as.function.is_variadic = is_variadic;
        fn_expr->as.function.body = body;

        JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
        stmt->kind = STMT_METHOD_DECL;
        stmt->line = line;
        stmt->as.method_decl.target = target;
        stmt->as.method_decl.key = final_key;
        stmt->as.method_decl.fn_expr = fn_expr;
        return stmt;
    }

    just_parser_consume(p, TOK_LPAREN, "Expected '(' after function name.");
    size_t param_count = 0;
    bool is_variadic = false;
    JustParam* params = just_parse_param_list(p, false, line, &param_count, &is_variadic);
    just_parser_consume(p, TOK_RPAREN, "Expected ')' after parameters.");
    just_parser_consume(p, TOK_LBRACE, "Expected '{' before function body.");
    JustStmt* body = just_parse_block(p);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_FUNCTION;
    stmt->line = line;
    stmt->as.function_decl.modifiers = modifiers;
    stmt->as.function_decl.name = name;
    stmt->as.function_decl.params = params;
    stmt->as.function_decl.param_count = param_count;
    stmt->as.function_decl.is_variadic = is_variadic;
    stmt->as.function_decl.body = body;
    return stmt;
}

static JustStmt* parse_enum_decl(Parser* p, uint8_t modifiers, int line) {
    just_parser_consume(p, TOK_IDENT, "Expected enum name.");
    JustIdent name = {
        .name = p->previous.start,
        .length = p->previous.length,
        .line = p->previous.line,
    };
    just_parser_consume(p, TOK_LBRACE, "Expected '{' before enum members.");

    JustEnumMember temp[200];
    size_t count = 0;

    while (!just_parser_check(p, TOK_RBRACE) && !just_parser_check(p, TOK_EOF) && !p->result.had_error) {
        if (count >= 200) {
            just_parser_error_at(p, p->current, "Too many members in enum (max 200).");
            break;
        }
        just_parser_consume(p, TOK_IDENT, "Expected enum member name.");
        JustIdent mname = {
            .name = p->previous.start,
            .length = p->previous.length,
            .line = p->previous.line,
        };
        for (size_t i = 0; i < count; i++) {
            if (temp[i].name.length == mname.length &&
                memcmp(temp[i].name.name, mname.name, mname.length) == 0) {
                just_parser_error_at(p, p->previous, "Duplicate enum member name.");
                break;
            }
        }
        JustExpr* val = nullptr;
        if (just_parser_match(p, TOK_EQUAL)) {
            val = just_parse_expression(p);
        }
        temp[count++] = (JustEnumMember){ .name = mname, .value = val };
        if (!just_parser_match(p, TOK_COMMA)) {
            break;
        }
    }

    just_parser_consume(p, TOK_RBRACE, "Expected '}' after enum members.");
    (void)just_parser_match(p, TOK_SEMICOLON);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_ENUM;
    stmt->line = line;
    stmt->as.enum_decl.modifiers = modifiers;
    stmt->as.enum_decl.name = name;
    stmt->as.enum_decl.member_count = count;
    if (count > 0) {
        stmt->as.enum_decl.members = (JustEnumMember*)just_arena_alloc(p->arena, sizeof(JustEnumMember) * count);
        memcpy(stmt->as.enum_decl.members, temp, sizeof(JustEnumMember) * count);
    }
    return stmt;
}

static JustStmt* parse_var_decl(Parser* p, uint8_t modifiers, int line) {
    JustIdent temp_names[32];
    size_t name_count = 0;
    do {
        if (name_count >= 32) {
            just_parser_error_at(p, p->current, "Too many variables in declaration (max 32).");
            break;
        }
        just_parser_consume(p, TOK_IDENT, "Expected variable name.");
        temp_names[name_count++] = (JustIdent){
            .name = p->previous.start,
            .length = p->previous.length,
            .line = p->previous.line,
        };
    } while (just_parser_match(p, TOK_COMMA));

    bool is_colon_eq = false;
    if (just_parser_match(p, TOK_COLON_EQUAL)) {
        is_colon_eq = true;
    } else if (!just_parser_match(p, TOK_EQUAL)) {
        just_parser_error_at(p, p->current, "Expected ':=' or '=' in variable declaration.");
    }

    JustExpr* temp_vals[32];
    size_t value_count = 0;
    do {
        if (value_count >= 32) {
            just_parser_error_at(p, p->current, "Too many initializer expressions (max 32).");
            break;
        }
        temp_vals[value_count++] = just_parse_expression(p);
    } while (just_parser_match(p, TOK_COMMA));

    (void)just_parser_match(p, TOK_SEMICOLON);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_VAR_DECL;
    stmt->line = line;
    stmt->as.var_decl.modifiers = modifiers;
    stmt->as.var_decl.is_decl = is_colon_eq || (modifiers != JUST_MOD_NONE);
    stmt->as.var_decl.name_count = name_count;
    stmt->as.var_decl.names = (JustIdent*)just_arena_alloc(p->arena, sizeof(JustIdent) * name_count);
    memcpy(stmt->as.var_decl.names, temp_names, sizeof(JustIdent) * name_count);

    stmt->as.var_decl.value_count = value_count;
    stmt->as.var_decl.values = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*) * value_count);
    memcpy(stmt->as.var_decl.values, temp_vals, sizeof(JustExpr*) * value_count);
    return stmt;
}

static JustStmt* parse_if_stmt(Parser* p, int line) {
    just_parser_consume(p, TOK_LPAREN, "Expected '(' after 'if'.");
    JustExpr* cond = just_parse_expression(p);
    just_parser_consume(p, TOK_RPAREN, "Expected ')' after if condition.");
    just_parser_consume(p, TOK_LBRACE, "Expected '{' before if body.");
    JustStmt* then_branch = just_parse_block(p);

    JustStmt* else_branch = nullptr;
    if (just_parser_match(p, TOK_ELSE)) {
        if (just_parser_match(p, TOK_IF)) {
            else_branch = parse_if_stmt(p, p->previous.line);
        } else {
            just_parser_consume(p, TOK_LBRACE, "Expected '{' before else body.");
            else_branch = just_parse_block(p);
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
    just_parser_consume(p, TOK_LPAREN, "Expected '(' after 'while'.");
    JustExpr* cond = just_parse_expression(p);
    just_parser_consume(p, TOK_RPAREN, "Expected ')' after while condition.");
    just_parser_consume(p, TOK_LBRACE, "Expected '{' before while body.");
    JustStmt* body = just_parse_block(p);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_WHILE;
    stmt->line = line;
    stmt->as.while_stmt.condition = cond;
    stmt->as.while_stmt.body = body;
    return stmt;
}

static JustStmt* parse_do_while_stmt(Parser* p, int line) {
    just_parser_consume(p, TOK_LBRACE, "Expected '{' after 'do'.");
    JustStmt* body = just_parse_block(p);
    just_parser_consume(p, TOK_WHILE, "Expected 'while' after do block.");
    just_parser_consume(p, TOK_LPAREN, "Expected '(' after 'while'.");
    JustExpr* cond = just_parse_expression(p);
    just_parser_consume(p, TOK_RPAREN, "Expected ')' after do-while condition.");
    (void)just_parser_match(p, TOK_SEMICOLON);

    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_DO_WHILE;
    stmt->line = line;
    stmt->as.do_while_stmt.body = body;
    stmt->as.do_while_stmt.condition = cond;
    return stmt;
}

static JustStmt* parse_for_stmt(Parser* p, int line) {
    bool has_paren = just_parser_match(p, TOK_LPAREN);

    // 1. Luau-style numeric `for i = start, limit [, step] { ... }`
    if (just_parser_check(p, TOK_IDENT) && just_parser_check_next(p, TOK_EQUAL)) {
        just_parser_advance(p); // loop variable ident
        JustIdent var = {
            .name = p->previous.start,
            .length = p->previous.length,
            .line = p->previous.line,
        };
        just_parser_consume(p, TOK_EQUAL, "Expected '=' after for loop variable.");
        JustExpr* start = just_parse_expression(p);
        just_parser_consume(p, TOK_COMMA, "Expected ',' after numeric for start value.");
        JustExpr* limit = just_parse_expression(p);
        JustExpr* step = nullptr;
        if (just_parser_match(p, TOK_COMMA)) {
            step = just_parse_expression(p);
        }
        if (has_paren) {
            just_parser_consume(p, TOK_RPAREN, "Expected ')' after for header.");
        }
        just_parser_consume(p, TOK_LBRACE, "Expected '{' before for body.");
        JustStmt* body = just_parse_block(p);

        JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
        stmt->kind = STMT_FOR;
        stmt->line = line;
        stmt->as.for_stmt.var = var;
        stmt->as.for_stmt.start = start;
        stmt->as.for_stmt.limit = limit;
        stmt->as.for_stmt.step = step;
        stmt->as.for_stmt.body = body;
        return stmt;
    }

    // 2. Luau-style generic `for k, v in iter { ... }`
    JustIdent temp_vars[16];
    size_t var_count = 0;
    do {
        if (var_count >= 16) {
            just_parser_error_at(p, p->current, "Too many loop variables in for-in (max 16).");
            break;
        }
        just_parser_consume(p, TOK_IDENT, "Expected loop variable name after 'for'.");
        temp_vars[var_count++] = (JustIdent){
            .name = p->previous.start,
            .length = p->previous.length,
            .line = p->previous.line,
        };
    } while (just_parser_match(p, TOK_COMMA));

    just_parser_consume(p, TOK_IN, "Expected 'in' or '=' in for loop.");
    JustExpr* iter = just_parse_expression(p);
    if (has_paren) {
        just_parser_consume(p, TOK_RPAREN, "Expected ')' after for-in iterator.");
    }
    just_parser_consume(p, TOK_LBRACE, "Expected '{' before for-in body.");
    JustStmt* body = just_parse_block(p);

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

static JustStmt* parse_return_stmt(Parser* p, int line) {
    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_RETURN;
    stmt->line = line;

    // Bare `return` if followed by `;`, `}`, EOF, or next line.
    if (just_parser_check(p, TOK_SEMICOLON) || just_parser_check(p, TOK_RBRACE) ||
        just_parser_check(p, TOK_EOF) || p->current.line > line) {
        (void)just_parser_match(p, TOK_SEMICOLON);
        return stmt;
    }

    JustExpr* temp_vals[32];
    size_t count = 0;
    do {
        if (count >= 32) {
            just_parser_error_at(p, p->current, "Too many return values (max 32).");
            break;
        }
        temp_vals[count++] = just_parse_expression(p);
    } while (just_parser_match(p, TOK_COMMA));

    (void)just_parser_match(p, TOK_SEMICOLON);
    stmt->as.return_stmt.value_count = count;
    stmt->as.return_stmt.values = (JustExpr**)just_arena_alloc(p->arena, sizeof(JustExpr*) * count);
    memcpy(stmt->as.return_stmt.values, temp_vals, sizeof(JustExpr*) * count);
    return stmt;
}

JustStmt* just_parse_statement(Parser* p) {
    if (just_parser_is_modifier_token(p->current.type)) {
        int line = p->current.line;
        uint8_t mods = parse_modifiers(p);
        if (just_parser_match(p, TOK_FUNCTION)) {
            return parse_function_decl(p, mods, line);
        }
        if (just_parser_match(p, TOK_ENUM)) {
            return parse_enum_decl(p, mods, line);
        }
        return parse_var_decl(p, mods, line);
    }

    if (just_parser_match(p, TOK_ENUM)) {
        return parse_enum_decl(p, JUST_MOD_NONE, p->previous.line);
    }

    if (just_parser_check(p, TOK_FUNCTION) && just_parser_check_next(p, TOK_IDENT)) {
        int line = p->current.line;
        just_parser_advance(p); // consume 'function'
        return parse_function_decl(p, JUST_MOD_NONE, line);
    }

    if (just_parser_check(p, TOK_IDENT) &&
        (just_parser_check_next(p, TOK_COLON_EQUAL) || just_parser_check_next(p, TOK_COMMA))) {
        return parse_var_decl(p, JUST_MOD_NONE, p->current.line);
    }

    if (just_parser_match(p, TOK_LBRACE)) {
        return just_parse_block(p);
    }
    if (just_parser_match(p, TOK_IF)) {
        return parse_if_stmt(p, p->previous.line);
    }
    if (just_parser_match(p, TOK_WHILE)) {
        return parse_while_stmt(p, p->previous.line);
    }
    if (just_parser_match(p, TOK_DO)) {
        return parse_do_while_stmt(p, p->previous.line);
    }
    if (just_parser_match(p, TOK_FOR)) {
        return parse_for_stmt(p, p->previous.line);
    }
    if (just_parser_match(p, TOK_BREAK)) {
        int line = p->previous.line;
        (void)just_parser_match(p, TOK_SEMICOLON);
        JustStmt* s = JUST_ARENA_NEW(p->arena, JustStmt);
        s->kind = STMT_BREAK;
        s->line = line;
        return s;
    }
    if (just_parser_match(p, TOK_CONTINUE)) {
        int line = p->previous.line;
        (void)just_parser_match(p, TOK_SEMICOLON);
        JustStmt* s = JUST_ARENA_NEW(p->arena, JustStmt);
        s->kind = STMT_CONTINUE;
        s->line = line;
        return s;
    }
    if (just_parser_match(p, TOK_RETURN)) {
        return parse_return_stmt(p, p->previous.line);
    }

    JustExpr* expr = just_parse_expression(p);
    (void)just_parser_match(p, TOK_SEMICOLON);
    JustStmt* stmt = JUST_ARENA_NEW(p->arena, JustStmt);
    stmt->kind = STMT_EXPR;
    stmt->line = expr != nullptr ? expr->line : p->previous.line;
    stmt->as.expr = expr;
    return stmt;
}

static JustParseResult parse_impl(
    const char* source,
    JustArena* arena,
    JustProgram* out_program,
    bool tolerant
) {
    Parser p = {0};
    just_lexer_init(&p.lexer, source);
    p.arena = arena;
    p.tolerant = tolerant;

    out_program->head = nullptr;
    out_program->tail = nullptr;
    out_program->count = 0;

    // Prime 2-token lookahead (current + next).
    p.current = just_lexer_next(&p.lexer);
    if (p.current.type == TOK_ERROR) {
        just_parser_error_at(&p, p.current, p.current.start);
        if (!tolerant) {
            return p.result;
        }
    }
    p.next = (p.current.type != TOK_EOF) ? just_lexer_next(&p.lexer) : p.current;

    while (!just_parser_check(&p, TOK_EOF) && (tolerant || !p.result.had_error)) {
        if (just_parser_match(&p, TOK_SEMICOLON)) {
            continue;
        }
        p.stmt_errored = false;
        int start_line = p.current.line;
        const char* start_ptr = p.current.start;
        JustStmt* stmt = just_parse_statement(&p);
        if (stmt != nullptr) {
            if (out_program->head == nullptr) {
                out_program->head = stmt;
                out_program->tail = stmt;
            } else {
                out_program->tail->next = stmt;
                out_program->tail = stmt;
            }
            out_program->count++;
        }
        if (!tolerant && (p.result.had_error || stmt == nullptr)) {
            break;
        }
        if (tolerant && (p.stmt_errored || stmt == nullptr)) {
            if (p.current.start == start_ptr && !just_parser_check(&p, TOK_EOF)) {
                just_parser_advance(&p);
            }
            parser_synchronize(&p, start_line);
        }
    }

    return p.result;
}

JustParseResult just_parse(const char* source, JustArena* arena, JustProgram* out_program) {
    return parse_impl(source, arena, out_program, false);
}

JustParseResult just_parse_tolerant(const char* source, JustArena* arena, JustProgram* out_program) {
    return parse_impl(source, arena, out_program, true);
}
