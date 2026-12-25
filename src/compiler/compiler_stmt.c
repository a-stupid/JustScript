#include "compiler_internal.h"

static void compile_var_decl(Compiler* c, const JustStmt* stmt) {
    size_t n_names = stmt->as.var_decl.name_count;
    size_t n_vals  = stmt->as.var_decl.value_count;
    uint8_t mods   = stmt->as.var_decl.modifiers;

    // Evaluate all RHS expressions onto the stack so `a, b = b, a` and
    // `q, r = divmod(17, 5)` both work cleanly.
    for (size_t i = 0; i < n_vals; i++) {
        const JustExpr* val = stmt->as.var_decl.values[i];
        bool is_last = (i + 1 == n_vals);
        if (is_last && n_vals < n_names && val->kind == EXPR_CALL) {
            uint8_t needed = (uint8_t)(n_names - i);
            just_comp_call_expr(c, val, needed);
        } else {
            just_comp_expr(c, val);
        }
    }

    // Pad with nil if fewer values than names (and last expr wasn't a multi-return call).
    size_t produced = n_vals;
    if (n_vals > 0 && n_vals < n_names && stmt->as.var_decl.values[n_vals - 1]->kind == EXPR_CALL) {
        produced = n_names;
    }
    while (produced < n_names) {
        just_comp_emit_byte(c, OP_NIL, stmt->line);
        produced++;
    }
    while (produced > n_names) {
        just_comp_emit_byte(c, OP_POP, stmt->line);
        produced--;
    }

    // Single variable declaration can bind directly (especially for new locals).
    if (n_names == 1) {
        just_comp_emit_store_var(c, &stmt->as.var_decl.names[0], mods, false, stmt->line);
        return;
    }

    // Multi-variable declaration/assignment: values are on stack [v0, v1, ..., v_{k-1}].
    // If declaring new locals (e.g. `local a, b = 1, 2`), bind slots in forward order!
    bool is_local_decl = (mods & (JUST_MOD_LOCAL | JUST_MOD_CONST | JUST_MOD_READONLY)) != 0 &&
                         (!c->is_top_level || c->scope_depth > 0);
    if (is_local_decl) {
        bool is_const = (mods & JUST_MOD_CONST) != 0;
        for (size_t i = 0; i < n_names; i++) {
            (void)just_comp_add_local(c, stmt->as.var_decl.names[i].name, stmt->as.var_decl.names[i].length, is_const, stmt->line);
        }
        return;
    }

    // Otherwise assign in reverse order (top of stack is last name).
    for (size_t i = n_names; i > 0; i--) {
        just_comp_emit_store_var(c, &stmt->as.var_decl.names[i - 1], mods, false, stmt->line);
    }
}

void just_comp_block_body(Compiler* c, const JustStmt* block) {
    for (const JustStmt* s = block->as.block.head; s != nullptr; s = s->next) {
        just_comp_stmt(c, s);
        if (c->module->result.had_error) {
            break;
        }
    }
}

void just_comp_stmt(Compiler* c, const JustStmt* stmt) {
    if (stmt == nullptr || c->module->result.had_error) {
        return;
    }

    switch (stmt->kind) {
        case STMT_EXPR:
            if (stmt->as.expr->kind == EXPR_ASSIGN && stmt->as.expr->as.assign.op == TOK_EQUAL) {
                just_comp_expr(c, stmt->as.expr->as.assign.value);
                just_comp_emit_store_var(c, &stmt->as.expr->as.assign.target, JUST_MOD_NONE, false, stmt->line);
            } else {
                just_comp_expr(c, stmt->as.expr);
                just_comp_emit_byte(c, OP_POP, stmt->line);
            }
            break;

        case STMT_BLOCK:
            just_comp_begin_scope(c);
            just_comp_block_body(c, stmt);
            just_comp_end_scope(c, stmt->line);
            break;

        case STMT_VAR_DECL:
            compile_var_decl(c, stmt);
            break;

        case STMT_FUNCTION: {
            const JustIdent* name = &stmt->as.function_decl.name;
            uint8_t mods = stmt->as.function_decl.modifiers;
            bool is_public = (mods & JUST_MOD_PUBLIC) != 0;
            bool is_const  = (mods & JUST_MOD_CONST) != 0;

            if (is_public && (!c->is_top_level || c->scope_depth > 0)) {
                just_comp_error(c, stmt->line, "'public' is only allowed at module top-level.");
                return;
            }

            JustObjString* fn_name = just_string_copy(c->module->heap, name->name, name->length);
            if (!c->is_top_level || c->scope_depth > 0) {
                int local_slot = just_comp_resolve_local_current_depth(c, name->name, name->length);
                if (local_slot != -1) {
                    if (c->locals[local_slot].is_const) {
                        just_comp_error(c, stmt->line, "Cannot redeclare const local variable in same scope.");
                        return;
                    }
                    if (is_const) {
                        c->locals[local_slot].is_const = true;
                    }
                } else {
                    just_comp_emit_byte(c, OP_NIL, stmt->line);
                    local_slot = just_comp_add_local(c, name->name, name->length, is_const, stmt->line);
                }
                just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)local_slot, stmt->line);
                just_comp_function_body(
                    c,
                    fn_name,
                    stmt->as.function_decl.params,
                    stmt->as.function_decl.param_count,
                    stmt->as.function_decl.is_variadic,
                    stmt->as.function_decl.body,
                    stmt->line
                );
                just_comp_emit_byte(c, OP_REGISTER_OVERLOAD, stmt->line);
                just_comp_emit_bytes(c, OP_SET_LOCAL, (uint8_t)local_slot, stmt->line);
                just_comp_emit_byte(c, OP_POP, stmt->line);
            } else {
                (void)just_comp_declare_module_sym(c, name->name, name->length, is_const, is_public, stmt->line);
                uint8_t name_const = just_comp_ident_constant(c, name->name, name->length, stmt->line);
                just_comp_emit_bytes(c, OP_GET_MODULE_OPT, name_const, stmt->line);
                just_comp_function_body(
                    c,
                    fn_name,
                    stmt->as.function_decl.params,
                    stmt->as.function_decl.param_count,
                    stmt->as.function_decl.is_variadic,
                    stmt->as.function_decl.body,
                    stmt->line
                );
                just_comp_emit_byte(c, OP_REGISTER_OVERLOAD, stmt->line);
                just_comp_emit_bytes(c, OP_SET_MODULE, name_const, stmt->line);
                if (is_public) {
                    just_comp_emit_bytes(c, OP_EXPORT_PUBLIC, name_const, stmt->line);
                }
                just_comp_emit_byte(c, OP_POP, stmt->line);
            }
            break;
        }

        case STMT_METHOD_DECL: {
            just_comp_expr(c, stmt->as.method_decl.target);
            just_comp_expr(c, stmt->as.method_decl.key);
            just_comp_expr(c, stmt->as.method_decl.fn_expr);
            just_comp_emit_byte(c, OP_DEFINE_METHOD, stmt->line);
            break;
        }

        case STMT_ENUM: {
            const JustIdent* name = &stmt->as.enum_decl.name;
            uint8_t mods = stmt->as.enum_decl.modifiers;
            if ((mods & JUST_MOD_PUBLIC) && (!c->is_top_level || c->scope_depth > 0)) {
                just_comp_error(c, stmt->line, "'public' is only allowed at module top-level.");
                return;
            }

            // Create table and bind as const variable first (readonly applied after populating).
            just_comp_emit_byte(c, OP_NEW_TABLE, stmt->line);
            uint8_t bind_mods = (uint8_t)((mods & (uint8_t)~JUST_MOD_READONLY) | JUST_MOD_CONST);
            just_comp_emit_store_var(c, name, bind_mods, false, stmt->line);

            just_comp_begin_scope(c);
            just_comp_emit_get_var(c, name->name, name->length, stmt->line);
            int tbl_slot = just_comp_add_local(c, "(enum tbl)", 10, true, stmt->line);

            size_t count = stmt->as.enum_decl.member_count;
            bool has_auto = false;
            for (size_t i = 0; i < count; i++) {
                if (stmt->as.enum_decl.members[i].value == nullptr) {
                    has_auto = true;
                    break;
                }
            }
            int next_slot = -1;
            if (has_auto) {
                just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_NUMBER(0.0), stmt->line);
                next_slot = just_comp_add_local(c, "(enum next)", 11, false, stmt->line);
            }

            for (size_t i = 0; i < count; i++) {
                const JustEnumMember* m = &stmt->as.enum_decl.members[i];
                int mline = m->name.line;
                if (m->value != nullptr) {
                    just_comp_expr(c, m->value);
                } else {
                    just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)next_slot, mline);
                }
                int m_slot = just_comp_add_local(c, m->name.name, m->name.length, true, mline);

                just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)tbl_slot, mline);
                JustObjString* kstr = just_string_copy(c->module->heap, m->name.name, m->name.length);
                just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_OBJ(kstr), mline);
                just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)m_slot, mline);
                just_comp_emit_byte(c, OP_INIT_FIELD, mline);
                just_comp_emit_byte(c, OP_POP, mline);

                if (i + 1 < count && stmt->as.enum_decl.members[i + 1].value == nullptr) {
                    just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)m_slot, mline);
                    just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_NUMBER(1.0), mline);
                    just_comp_emit_byte(c, OP_ADD, mline);
                    just_comp_emit_bytes(c, OP_SET_LOCAL, (uint8_t)next_slot, mline);
                    just_comp_emit_byte(c, OP_POP, mline);
                }
            }

            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)tbl_slot, stmt->line);
            just_comp_emit_byte(c, OP_MAKE_ENUM, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);
            just_comp_end_scope(c, stmt->line);
            break;
        }

        case STMT_IF: {
            just_comp_expr(c, stmt->as.if_stmt.condition);
            size_t then_jump = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);
            just_comp_stmt(c, stmt->as.if_stmt.then_branch);

            size_t else_jump = just_comp_emit_jump(c, OP_JUMP, stmt->line);
            just_comp_patch_jump(c, then_jump, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            if (stmt->as.if_stmt.else_branch != nullptr) {
                just_comp_stmt(c, stmt->as.if_stmt.else_branch);
            }
            just_comp_patch_jump(c, else_jump, stmt->line);
            break;
        }

        case STMT_WHILE: {
            size_t loop_start = just_comp_chunk(c)->count;
            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = true,
                .continue_target = loop_start,
            };
            c->loop = &loop;

            just_comp_expr(c, stmt->as.while_stmt.condition);
            size_t exit_jump = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            just_comp_stmt(c, stmt->as.while_stmt.body);
            just_comp_emit_loop(c, loop_start, stmt->line);

            just_comp_patch_jump(c, exit_jump, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            for (size_t i = 0; i < loop.break_count; i++) {
                just_comp_patch_jump(c, loop.break_jumps[i], stmt->line);
            }
            c->loop = loop.enclosing;
            break;
        }

        case STMT_DO_WHILE: {
            size_t loop_start = just_comp_chunk(c)->count;
            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = false,
            };
            c->loop = &loop;

            just_comp_stmt(c, stmt->as.do_while_stmt.body);

            for (size_t i = 0; i < loop.continue_count; i++) {
                just_comp_patch_jump(c, loop.continue_jumps[i], stmt->line);
            }

            just_comp_expr(c, stmt->as.do_while_stmt.condition);
            size_t exit_jump = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);
            just_comp_emit_loop(c, loop_start, stmt->line);

            just_comp_patch_jump(c, exit_jump, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            for (size_t i = 0; i < loop.break_count; i++) {
                just_comp_patch_jump(c, loop.break_jumps[i], stmt->line);
            }
            c->loop = loop.enclosing;
            break;
        }

        case STMT_FOR: {
            // Luau-style numeric for: `for var = start, limit [, step] { body }`
            just_comp_begin_scope(c);

            // Hidden control locals evaluated once: (for idx), (for limit), (for step)
            just_comp_expr(c, stmt->as.for_stmt.start);
            int idx_slot = just_comp_add_local(c, "(for idx)", 9, false, stmt->line);

            just_comp_expr(c, stmt->as.for_stmt.limit);
            int limit_slot = just_comp_add_local(c, "(for limit)", 11, true, stmt->line);

            if (stmt->as.for_stmt.step != nullptr) {
                just_comp_expr(c, stmt->as.for_stmt.step);
            } else {
                just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_NUMBER(1.0), stmt->line);
            }
            int step_slot = just_comp_add_local(c, "(for step)", 10, true, stmt->line);

            size_t loop_start = just_comp_chunk(c)->count;

            // Condition: step < 0 ? (idx >= limit) : (idx <= limit)
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)step_slot, stmt->line);
            just_chunk_write_constant(c->module->heap, just_comp_chunk(c), JUST_NUMBER(0.0), stmt->line);
            just_comp_emit_byte(c, OP_LESS, stmt->line);
            size_t pos_check = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)idx_slot, stmt->line);
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)limit_slot, stmt->line);
            just_comp_emit_byte(c, OP_GREATER_EQUAL, stmt->line);
            size_t cond_done = just_comp_emit_jump(c, OP_JUMP, stmt->line);

            just_comp_patch_jump(c, pos_check, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)idx_slot, stmt->line);
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)limit_slot, stmt->line);
            just_comp_emit_byte(c, OP_LESS_EQUAL, stmt->line);

            just_comp_patch_jump(c, cond_done, stmt->line);
            size_t exit_jump = just_comp_emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = false,
            };
            c->loop = &loop;

            // Fresh per-iteration visible loop variable so closures capture each iteration's value!
            just_comp_begin_scope(c);
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)idx_slot, stmt->line);
            (void)just_comp_add_local(
                c,
                stmt->as.for_stmt.var.name,
                stmt->as.for_stmt.var.length,
                false,
                stmt->as.for_stmt.var.line
            );

            just_comp_stmt(c, stmt->as.for_stmt.body);
            just_comp_end_scope(c, stmt->line);

            for (size_t i = 0; i < loop.continue_count; i++) {
                just_comp_patch_jump(c, loop.continue_jumps[i], stmt->line);
            }

            // idx = idx + step
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)idx_slot, stmt->line);
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)step_slot, stmt->line);
            just_comp_emit_byte(c, OP_ADD, stmt->line);
            just_comp_emit_bytes(c, OP_SET_LOCAL, (uint8_t)idx_slot, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            just_comp_emit_loop(c, loop_start, stmt->line);

            just_comp_patch_jump(c, exit_jump, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            for (size_t i = 0; i < loop.break_count; i++) {
                just_comp_patch_jump(c, loop.break_jumps[i], stmt->line);
            }

            c->loop = loop.enclosing;
            just_comp_end_scope(c, stmt->line);
            break;
        }

        case STMT_FOR_IN: {
            just_comp_begin_scope(c);
            // Hidden iterator function local (supports generalized iteration over plain tables).
            just_comp_expr(c, stmt->as.for_in_stmt.iterator);
            just_comp_emit_byte(c, OP_PREP_ITER, stmt->line);
            int iter_slot = just_comp_add_local(c, "(iter)", 6, true, stmt->line);

            size_t loop_start = just_comp_chunk(c)->count;

            just_comp_begin_scope(c);
            // Call iterator() expecting `var_count` results.
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)iter_slot, stmt->line);
            just_comp_emit_byte(c, OP_CALL, stmt->line);
            just_comp_emit_byte(c, 0, stmt->line);
            just_comp_emit_byte(c, (uint8_t)stmt->as.for_in_stmt.var_count, stmt->line);

            int first_var_slot = -1;
            for (size_t i = 0; i < stmt->as.for_in_stmt.var_count; i++) {
                int s = just_comp_add_local(
                    c,
                    stmt->as.for_in_stmt.vars[i].name,
                    stmt->as.for_in_stmt.vars[i].length,
                    false,
                    stmt->as.for_in_stmt.vars[i].line
                );
                if (i == 0) first_var_slot = s;
            }

            // Stop when first loop variable is nil.
            just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)first_var_slot, stmt->line);
            just_comp_emit_byte(c, OP_NIL, stmt->line);
            just_comp_emit_byte(c, OP_EQUAL, stmt->line);
            size_t exit_jump = just_comp_emit_jump(c, OP_JUMP_IF_TRUE, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);

            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = false,
            };
            c->loop = &loop;

            just_comp_stmt(c, stmt->as.for_in_stmt.body);

            for (size_t i = 0; i < loop.continue_count; i++) {
                just_comp_patch_jump(c, loop.continue_jumps[i], stmt->line);
            }

            just_comp_end_scope(c, stmt->line);
            just_comp_emit_loop(c, loop_start, stmt->line);

            just_comp_patch_jump(c, exit_jump, stmt->line);
            just_comp_emit_byte(c, OP_POP, stmt->line);
            // Pop loop variables on normal exit.
            for (size_t i = 0; i < stmt->as.for_in_stmt.var_count; i++) {
                just_comp_emit_byte(c, OP_POP, stmt->line);
            }

            for (size_t i = 0; i < loop.break_count; i++) {
                just_comp_patch_jump(c, loop.break_jumps[i], stmt->line);
            }

            c->loop = loop.enclosing;
            just_comp_end_scope(c, stmt->line);
            break;
        }

        case STMT_BREAK: {
            if (c->loop == nullptr) {
                just_comp_error(c, stmt->line, "'break' can only be used inside a loop.");
                return;
            }
            just_comp_pop_locals_to_depth(c, c->loop->scope_depth, stmt->line);
            if (c->loop->break_count >= JUST_MAX_LOOP_JUMPS) {
                just_comp_error(c, stmt->line, "Too many 'break' statements in loop.");
                return;
            }
            c->loop->break_jumps[c->loop->break_count++] = just_comp_emit_jump(c, OP_JUMP, stmt->line);
            break;
        }

        case STMT_CONTINUE: {
            if (c->loop == nullptr) {
                just_comp_error(c, stmt->line, "'continue' can only be used inside a loop.");
                return;
            }
            just_comp_pop_locals_to_depth(c, c->loop->scope_depth, stmt->line);
            if (c->loop->has_continue_target) {
                just_comp_emit_loop(c, c->loop->continue_target, stmt->line);
            } else {
                if (c->loop->continue_count >= JUST_MAX_LOOP_JUMPS) {
                    just_comp_error(c, stmt->line, "Too many 'continue' statements in loop.");
                    return;
                }
                c->loop->continue_jumps[c->loop->continue_count++] = just_comp_emit_jump(c, OP_JUMP, stmt->line);
            }
            break;
        }

        case STMT_RETURN: {
            size_t count = stmt->as.return_stmt.value_count;
            for (size_t i = 0; i < count; i++) {
                just_comp_expr(c, stmt->as.return_stmt.values[i]);
            }
            just_comp_emit_bytes(c, OP_RETURN, (uint8_t)count, stmt->line);
            break;
        }
    }
}

