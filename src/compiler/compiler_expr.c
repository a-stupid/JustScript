#include "compiler_internal.h"

static void emit_call_after_callee(Compiler* c, const JustExpr* expr, uint8_t expected_results) {
    size_t pos_count = 0;
    if (expr->as.call.is_method) {
        uint8_t mconst = just_comp_ident_constant(
            c,
            expr->as.call.method_name.name,
            expr->as.call.method_name.length,
            expr->line
        );
        just_comp_emit_bytes(c, OP_GET_METHOD, mconst, expr->line);
        pos_count = 1; // receiver `self` is already pushed as arg 0
    }

    size_t named_count = 0;
    bool has_spread = false;
    for (size_t i = 0; i < expr->as.call.arg_count; i++) {
        if (expr->as.call.args[i].is_named) {
            named_count++;
        }
        if (expr->as.call.args[i].is_spread) {
            has_spread = true;
        }
    }

    if (has_spread) {
        // Build positional+spread args array table, then push any named pairs after it.
        just_comp_emit_byte(c, OP_NEW_TABLE, expr->line);
        for (size_t i = 0; i < expr->as.call.arg_count; i++) {
            const JustCallArg* arg = &expr->as.call.args[i];
            if (!arg->is_named) {
                just_comp_expr(c, arg->value);
                just_comp_emit_byte(c, arg->is_spread ? OP_SPREAD_ARRAY : OP_APPEND_ARRAY, expr->line);
            }
        }
        for (size_t i = 0; i < expr->as.call.arg_count; i++) {
            const JustCallArg* arg = &expr->as.call.args[i];
            if (arg->is_named) {
                JustObjString* kstr = just_string_copy(c->module->heap, arg->name.name, arg->name.length);
                just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_OBJ(kstr), arg->name.line);
                just_comp_expr(c, arg->value);
            }
        }
        just_comp_emit_byte(c, OP_CALL_SPREAD, expr->line);
        just_comp_emit_byte(c, (uint8_t)pos_count, expr->line);
        just_comp_emit_byte(c, (uint8_t)named_count, expr->line);
        just_comp_emit_byte(c, expected_results, expr->line);
        return;
    }

    if (named_count == 0) {
        for (size_t i = 0; i < expr->as.call.arg_count; i++) {
            just_comp_expr(c, expr->as.call.args[i].value);
        }
        just_comp_emit_byte(c, OP_CALL, expr->line);
        just_comp_emit_byte(c, (uint8_t)(pos_count + expr->as.call.arg_count), expr->line);
        just_comp_emit_byte(c, expected_results, expr->line);
        return;
    }

    size_t explicit_pos = 0;
    for (size_t i = 0; i < expr->as.call.arg_count; i++) {
        const JustCallArg* arg = &expr->as.call.args[i];
        if (!arg->is_named) {
            just_comp_expr(c, arg->value);
            explicit_pos++;
        } else {
            JustObjString* kstr = just_string_copy(c->module->heap, arg->name.name, arg->name.length);
            just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_OBJ(kstr), arg->name.line);
            just_comp_expr(c, arg->value);
        }
    }

    just_comp_emit_byte(c, OP_CALL_NAMED, expr->line);
    just_comp_emit_byte(c, (uint8_t)(pos_count + explicit_pos), expr->line);
    just_comp_emit_byte(c, (uint8_t)named_count, expr->line);
    just_comp_emit_byte(c, expected_results, expr->line);
}

static bool chain_has_optional(const JustExpr* expr) {
    const JustExpr* cur = expr;
    while (cur != nullptr) {
        if (cur->kind == EXPR_INDEX) {
            if (cur->as.index_expr.is_optional) return true;
            cur = cur->as.index_expr.object;
        } else if (cur->kind == EXPR_CALL) {
            if (cur->as.call.is_optional) return true;
            cur = cur->as.call.callee;
        } else {
            break;
        }
    }
    return false;
}

static void compile_optional_chain(Compiler* c, const JustExpr* expr, uint8_t expected_results) {
    const JustExpr* steps[128];
    size_t count = 0;
    const JustExpr* cur = expr;
    while (cur != nullptr && (cur->kind == EXPR_INDEX || cur->kind == EXPR_CALL)) {
        if (count >= 128) {
            just_comp_error(c, cur->line, "Optional chaining depth too deep (max 128).");
            return;
        }
        steps[count++] = cur;
        cur = (cur->kind == EXPR_INDEX) ? cur->as.index_expr.object : cur->as.call.callee;
    }

    // Evaluate base expression onto stack.
    just_comp_expr(c, cur);

    size_t nil_jumps[128];
    size_t nil_jump_count = 0;

    for (size_t rev = count; rev > 0; rev--) {
        const JustExpr* step = steps[rev - 1];
        bool is_last = (rev == 1);
        bool is_opt = (step->kind == EXPR_INDEX) ? step->as.index_expr.is_optional : step->as.call.is_optional;

        if (is_opt) {
            // Stack: [val] -> if val == nil, short-circuit to nil_landing leaving [nil].
            just_comp_emit_byte(c, OP_DUP, step->line);
            just_comp_emit_byte(c, OP_NIL, step->line);
            just_comp_emit_byte(c, OP_EQUAL, step->line);
            size_t not_nil = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, step->line);
            just_comp_emit_byte(c, OP_POP, step->line); // pop `true`
            nil_jumps[nil_jump_count++] = just_comp_emit_jump(c, OP_JUMP, step->line);
            just_comp_patch_jump(c, not_nil, step->line);
            just_comp_emit_byte(c, OP_POP, step->line); // pop `false`
        }

        if (step->kind == EXPR_INDEX) {
            just_comp_expr(c, step->as.index_expr.key);
            just_comp_emit_byte(c, OP_GET_TABLE, step->line);
        } else {
            uint8_t exp = is_last ? expected_results : 1;
            emit_call_after_callee(c, step, exp);
        }
    }

    if (expected_results > 1) {
        size_t done_jump = just_comp_emit_jump(c, OP_JUMP, expr->line);
        for (size_t i = 0; i < nil_jump_count; i++) {
            just_comp_patch_jump(c, nil_jumps[i], expr->line);
        }
        // Short-circuit landed with 1 nil; pad remaining expected_results - 1 nils.
        for (uint8_t i = 1; i < expected_results; i++) {
            just_comp_emit_byte(c, OP_NIL, expr->line);
        }
        just_comp_patch_jump(c, done_jump, expr->line);
    } else {
        for (size_t i = 0; i < nil_jump_count; i++) {
            just_comp_patch_jump(c, nil_jumps[i], expr->line);
        }
    }
}

void just_comp_call_expr(Compiler* c, const JustExpr* expr, uint8_t expected_results) {
    if (chain_has_optional(expr)) {
        compile_optional_chain(c, expr, expected_results);
        return;
    }
    just_comp_expr(c, expr->as.call.callee);
    emit_call_after_callee(c, expr, expected_results);
}

static void compile_match_expr(Compiler* c, const JustExpr* expr) {
    just_comp_expr(c, expr->as.match_expr.subject);

    size_t end_jumps[128];
    size_t end_jump_count = 0;
    bool has_wildcard = false;

    for (size_t i = 0; i < expr->as.match_expr.arm_count; i++) {
        const JustMatchArm* arm = &expr->as.match_expr.arms[i];
        if (arm->is_wildcard) {
            has_wildcard = true;
            just_comp_emit_byte(c, OP_POP, arm->line); // pop subject
            if (arm->body_block != nullptr) {
                just_comp_begin_scope(c);
                just_comp_block_body(c, arm->body_block);
                just_comp_end_scope(c, arm->line);
                just_comp_emit_byte(c, OP_NIL, arm->line);
            } else {
                just_comp_expr(c, arm->body_expr);
            }
            if (end_jump_count < 128) {
                end_jumps[end_jump_count++] = just_comp_emit_jump(c, OP_JUMP, arm->line);
            }
            break;
        }

        size_t body_jumps[32];
        size_t body_jump_count = 0;
        for (size_t j = 0; j < arm->pattern_count; j++) {
            just_comp_emit_byte(c, OP_DUP, arm->line);
            just_comp_expr(c, arm->patterns[j]);
            just_comp_emit_byte(c, OP_EQUAL, arm->line);
            if (body_jump_count < 32) {
                body_jumps[body_jump_count++] = just_comp_emit_jump(c, OP_JUMP_IF_TRUE, arm->line);
            }
            just_comp_emit_byte(c, OP_POP, arm->line);
        }

        size_t skip_arm = just_comp_emit_jump(c, OP_JUMP, arm->line);

        for (size_t j = 0; j < body_jump_count; j++) {
            just_comp_patch_jump(c, body_jumps[j], arm->line);
        }
        just_comp_emit_byte(c, OP_POP, arm->line); // pop `true` from OP_EQUAL
        just_comp_emit_byte(c, OP_POP, arm->line); // pop subject

        if (arm->body_block != nullptr) {
            just_comp_begin_scope(c);
            just_comp_block_body(c, arm->body_block);
            just_comp_end_scope(c, arm->line);
            just_comp_emit_byte(c, OP_NIL, arm->line);
        } else {
            just_comp_expr(c, arm->body_expr);
        }

        if (end_jump_count < 128) {
            end_jumps[end_jump_count++] = just_comp_emit_jump(c, OP_JUMP, arm->line);
        }

        just_comp_patch_jump(c, skip_arm, arm->line);
    }

    if (!has_wildcard) {
        just_comp_emit_byte(c, OP_POP, expr->line); // pop subject
        just_comp_emit_byte(c, OP_NIL, expr->line); // default result when no arm matches
    }

    for (size_t i = 0; i < end_jump_count; i++) {
        just_comp_patch_jump(c, end_jumps[i], expr->line);
    }
}

void just_comp_expr(Compiler* c, const JustExpr* expr) {
    if (expr == nullptr || c->module->result.had_error) {
        return;
    }

    switch (expr->kind) {
        case EXPR_NIL:
            just_comp_emit_byte(c, OP_NIL, expr->line);
            break;

        case EXPR_BOOL:
            just_comp_emit_byte(c, expr->as.boolean ? OP_TRUE : OP_FALSE, expr->line);
            break;

        case EXPR_NUMBER:
            just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_NUMBER(expr->as.number), expr->line);
            break;

        case EXPR_STRING: {
            JustObjString* str = just_string_copy(c->module->heap, expr->as.string.chars, expr->as.string.length);
            just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_OBJ(str), expr->line);
            break;
        }

        case EXPR_IDENT:
            just_comp_emit_get_var(c, expr->as.ident.name, expr->as.ident.length, expr->line);
            break;

        case EXPR_UNARY:
            just_comp_expr(c, expr->as.unary.operand);
            switch (expr->as.unary.op) {
                case TOK_MINUS: just_comp_emit_byte(c, OP_NEGATE, expr->line); break;
                case TOK_BANG:  just_comp_emit_byte(c, OP_NOT, expr->line); break;
                case TOK_TILDE: just_comp_emit_byte(c, OP_BNOT, expr->line); break;
                case TOK_HASH:  just_comp_emit_byte(c, OP_LEN, expr->line); break;
                default:
                    just_comp_error(c, expr->line, "Unsupported unary operator.");
                    break;
            }
            break;

        case EXPR_BINARY:
            just_comp_expr(c, expr->as.binary.left);
            just_comp_expr(c, expr->as.binary.right);
            switch (expr->as.binary.op) {
                case TOK_PLUS:            just_comp_emit_byte(c, OP_ADD, expr->line); break;
                case TOK_MINUS:           just_comp_emit_byte(c, OP_SUB, expr->line); break;
                case TOK_STAR:            just_comp_emit_byte(c, OP_MUL, expr->line); break;
                case TOK_SLASH:           just_comp_emit_byte(c, OP_DIV, expr->line); break;
                case TOK_PERCENT:         just_comp_emit_byte(c, OP_MOD, expr->line); break;
                case TOK_DOT_DOT:         just_comp_emit_byte(c, OP_CONCAT, expr->line); break;
                case TOK_AMP:             just_comp_emit_byte(c, OP_BAND, expr->line); break;
                case TOK_PIPE:            just_comp_emit_byte(c, OP_BOR, expr->line); break;
                case TOK_CARET:           just_comp_emit_byte(c, OP_BXOR, expr->line); break;
                case TOK_LESS_LESS:       just_comp_emit_byte(c, OP_SHL, expr->line); break;
                case TOK_GREATER_GREATER: just_comp_emit_byte(c, OP_SHR, expr->line); break;
                case TOK_EQUAL_EQUAL:     just_comp_emit_byte(c, OP_EQUAL, expr->line); break;
                case TOK_BANG_EQUAL:      just_comp_emit_byte(c, OP_NOT_EQUAL, expr->line); break;
                case TOK_LESS:            just_comp_emit_byte(c, OP_LESS, expr->line); break;
                case TOK_LESS_EQUAL:      just_comp_emit_byte(c, OP_LESS_EQUAL, expr->line); break;
                case TOK_GREATER:         just_comp_emit_byte(c, OP_GREATER, expr->line); break;
                case TOK_GREATER_EQUAL:   just_comp_emit_byte(c, OP_GREATER_EQUAL, expr->line); break;
                default:
                    just_comp_error(c, expr->line, "Unsupported binary operator.");
                    break;
            }
            break;

        case EXPR_LOGICAL: {
            if (expr->as.logical.op == TOK_QUESTION_QUESTION) {
                // Short-circuit nullish coalescing: evaluates right iff left == nil.
                just_comp_expr(c, expr->as.logical.left);
                just_comp_emit_byte(c, OP_DUP, expr->line);
                just_comp_emit_byte(c, OP_NIL, expr->line);
                just_comp_emit_byte(c, OP_EQUAL, expr->line);
                size_t not_nil = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, expr->line);
                just_comp_emit_byte(c, OP_POP, expr->line); // pop `true`
                just_comp_emit_byte(c, OP_POP, expr->line); // pop `nil`
                just_comp_expr(c, expr->as.logical.right);
                size_t end_jump = just_comp_emit_jump(c, OP_JUMP, expr->line);
                just_comp_patch_jump(c, not_nil, expr->line);
                just_comp_emit_byte(c, OP_POP, expr->line); // pop `false`, keep left
                just_comp_patch_jump(c, end_jump, expr->line);
                break;
            }
            just_comp_expr(c, expr->as.logical.left);
            JustOpCode jump_op = (expr->as.logical.op == TOK_AMP_AMP)
                ? OP_JUMP_IF_FALSE
                : OP_JUMP_IF_TRUE;
            size_t end_jump = just_comp_emit_jump(c, jump_op, expr->line);
            just_comp_emit_byte(c, OP_POP, expr->line);
            just_comp_expr(c, expr->as.logical.right);
            just_comp_patch_jump(c, end_jump, expr->line);
            break;
        }

        case EXPR_TERNARY: {
            just_comp_expr(c, expr->as.ternary.condition);
            size_t else_jump = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, expr->line);
            just_comp_emit_byte(c, OP_POP, expr->line);
            just_comp_expr(c, expr->as.ternary.then_branch);
            size_t end_jump = just_comp_emit_jump(c, OP_JUMP, expr->line);
            just_comp_patch_jump(c, else_jump, expr->line);
            just_comp_emit_byte(c, OP_POP, expr->line);
            just_comp_expr(c, expr->as.ternary.else_branch);
            just_comp_patch_jump(c, end_jump, expr->line);
            break;
        }

        case EXPR_ASSIGN: {
            const JustIdent* target = &expr->as.assign.target;
            if (expr->as.assign.op == TOK_EQUAL) {
                just_comp_expr(c, expr->as.assign.value);
                just_comp_emit_store_var(c, target, JUST_MOD_NONE, false, true, expr->line);
            } else {
                // Compound assignment: target = target <op> value
                just_comp_emit_get_var(c, target->name, target->length, expr->line);
                just_comp_expr(c, expr->as.assign.value);
                just_comp_emit_byte(c, just_comp_compound_op(expr->as.assign.op), expr->line);
                just_comp_emit_store_var(c, target, JUST_MOD_NONE, false, true, expr->line);
            }
            break;
        }

        case EXPR_CALL:
            just_comp_call_expr(c, expr, 1);
            break;

        case EXPR_FUNCTION: {
            JustObjString* fn_name = nullptr;
            if (expr->as.function.name.name != nullptr) {
                fn_name = just_string_copy(
                    c->module->heap,
                    expr->as.function.name.name,
                    expr->as.function.name.length
                );
            }
            just_comp_function_body(
                c,
                fn_name,
                expr->as.function.params,
                expr->as.function.param_count,
                expr->as.function.is_variadic,
                expr->as.function.body,
                expr->line
            );
            break;
        }

        case EXPR_MATCH:
            compile_match_expr(c, expr);
            break;

        case EXPR_TABLE_LITERAL:
            just_comp_emit_byte(c, OP_NEW_TABLE, expr->line);
            if (!expr->as.table_lit.has_spread) {
                for (size_t i = 0; i < expr->as.table_lit.field_count; i++) {
                    just_comp_expr(c, expr->as.table_lit.fields[i].key);
                    just_comp_expr(c, expr->as.table_lit.fields[i].value);
                    just_comp_emit_byte(c, OP_INIT_FIELD, expr->line);
                }
            } else if (expr->as.table_lit.is_array) {
                for (size_t i = 0; i < expr->as.table_lit.field_count; i++) {
                    just_comp_expr(c, expr->as.table_lit.fields[i].value);
                    just_comp_emit_byte(
                        c,
                        expr->as.table_lit.fields[i].is_spread ? OP_SPREAD_ARRAY : OP_APPEND_ARRAY,
                        expr->line
                    );
                }
            } else {
                for (size_t i = 0; i < expr->as.table_lit.field_count; i++) {
                    const JustTableField* f = &expr->as.table_lit.fields[i];
                    if (f->is_spread) {
                        just_comp_expr(c, f->value);
                        just_comp_emit_byte(c, OP_SPREAD_TABLE, expr->line);
                    } else {
                        just_comp_expr(c, f->key);
                        just_comp_expr(c, f->value);
                        just_comp_emit_byte(c, OP_INIT_FIELD, expr->line);
                    }
                }
            }
            break;

        case EXPR_INDEX:
            if (chain_has_optional(expr)) {
                compile_optional_chain(c, expr, 1);
            } else {
                just_comp_expr(c, expr->as.index_expr.object);
                just_comp_expr(c, expr->as.index_expr.key);
                just_comp_emit_byte(c, OP_GET_TABLE, expr->line);
            }
            break;

        case EXPR_SET_INDEX:
            just_comp_expr(c, expr->as.set_index.object);
            just_comp_expr(c, expr->as.set_index.key);
            if (expr->as.set_index.op == TOK_EQUAL) {
                just_comp_expr(c, expr->as.set_index.value);
                just_comp_emit_byte(c, OP_SET_TABLE, expr->line);
            } else {
                // t[k] <op>= v without re-evaluating t or k
                just_comp_emit_byte(c, OP_DUP2, expr->line);
                just_comp_emit_byte(c, OP_GET_TABLE, expr->line);
                just_comp_expr(c, expr->as.set_index.value);
                just_comp_emit_byte(c, just_comp_compound_op(expr->as.set_index.op), expr->line);
                just_comp_emit_byte(c, OP_SET_TABLE, expr->line);
            }
            break;

        case EXPR_ERROR:
        case EXPR_INCOMPLETE_MEMBER:
            just_comp_error(c, expr->line, "Invalid syntax expression.");
            break;
    }
}

