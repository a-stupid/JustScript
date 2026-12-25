#include "compiler.h"

#include <stdio.h>
#include <string.h>

enum : size_t {
    JUST_MAX_LOCALS        = 256,
    JUST_MAX_UPVALUES      = 256,
    JUST_MAX_MODULE_SYMS   = 512,
    JUST_MAX_LOOP_JUMPS    = 128,
};

typedef struct {
    const char* name;
    size_t length;
    int depth;
    bool is_const;
    bool is_captured;
} Local;

typedef struct {
    uint8_t index;
    bool is_local;
    bool is_const;
} Upvalue;

typedef struct {
    const char* name;
    size_t length;
    bool is_const;
    bool is_public;
} ModuleSym;

typedef struct {
    JustHeap* heap;
    ModuleSym syms[JUST_MAX_MODULE_SYMS];
    size_t sym_count;
    JustCompileResult result;
} ModuleState;

typedef struct LoopContext {
    struct LoopContext* enclosing;
    int scope_depth;
    bool has_continue_target;
    size_t continue_target;
    size_t break_jumps[JUST_MAX_LOOP_JUMPS];
    size_t break_count;
    size_t continue_jumps[JUST_MAX_LOOP_JUMPS];
    size_t continue_count;
} LoopContext;

typedef struct Compiler {
    struct Compiler* enclosing;
    ModuleState* module;
    JustObjFunction* function;
    bool is_top_level;

    Local locals[JUST_MAX_LOCALS];
    int local_count;
    int scope_depth;

    Upvalue upvalues[JUST_MAX_UPVALUES];
    LoopContext* loop;
} Compiler;

static JustChunk* current_chunk(Compiler* c) {
    return &c->function->chunk;
}

static void compile_error(Compiler* c, int line, const char* message) {
    if (c->module->result.had_error) {
        return;
    }
    c->module->result.had_error = true;
    snprintf(
        c->module->result.error_message,
        sizeof(c->module->result.error_message),
        "[line %d] Compile error: %s",
        line,
        message
    );
}

static bool ident_equals(const char* a, size_t alen, const char* b, size_t blen) {
    return alen == blen && memcmp(a, b, alen) == 0;
}

static void emit_byte(Compiler* c, uint8_t byte, int line) {
    just_chunk_write(c->module->heap, current_chunk(c), byte, line);
}

static void emit_bytes(Compiler* c, uint8_t b1, uint8_t b2, int line) {
    emit_byte(c, b1, line);
    emit_byte(c, b2, line);
}

static uint8_t make_constant(Compiler* c, JustValue value, int line) {
    size_t idx = just_chunk_add_constant(c->module->heap, current_chunk(c), value);
    if (idx > UINT8_MAX) {
        compile_error(c, line, "Too many constants in one function (max 256).");
        return 0;
    }
    return (uint8_t)idx;
}

static uint8_t identifier_constant(Compiler* c, const char* name, size_t length, int line) {
    JustObjString* str = just_string_copy(c->module->heap, name, length);
    return make_constant(c, JUST_OBJ(str), line);
}

static size_t emit_jump(Compiler* c, JustOpCode op, int line) {
    emit_byte(c, op, line);
    emit_byte(c, 0xffu, line);
    emit_byte(c, 0xffu, line);
    return current_chunk(c)->count - 2;
}

static void patch_jump(Compiler* c, size_t offset, int line) {
    size_t jump = current_chunk(c)->count - offset - 2;
    if (jump > UINT16_MAX) {
        compile_error(c, line, "Jump offset too large.");
        return;
    }
    current_chunk(c)->code[offset] = (uint8_t)((jump >> 8) & 0xffu);
    current_chunk(c)->code[offset + 1] = (uint8_t)(jump & 0xffu);
}

static void emit_loop(Compiler* c, size_t loop_start, int line) {
    emit_byte(c, OP_LOOP, line);
    size_t offset = current_chunk(c)->count - loop_start + 2;
    if (offset > UINT16_MAX) {
        compile_error(c, line, "Loop body too large.");
        return;
    }
    emit_byte(c, (uint8_t)((offset >> 8) & 0xffu), line);
    emit_byte(c, (uint8_t)(offset & 0xffu), line);
}

static void compiler_init(Compiler* c, Compiler* enclosing, ModuleState* module, bool is_top_level, JustObjString* name) {
    c->enclosing = enclosing;
    c->module = module;
    c->function = just_function_new(module->heap);
    c->function->name = name;
    c->is_top_level = is_top_level;
    c->local_count = 0;
    c->scope_depth = 0;
    c->loop = nullptr;

    // Reserve slot 0 for the active closure.
    Local* slot0 = &c->locals[c->local_count++];
    slot0->name = "";
    slot0->length = 0;
    slot0->depth = 0;
    slot0->is_const = true;
    slot0->is_captured = false;
}

static void begin_scope(Compiler* c) {
    c->scope_depth++;
}

static void end_scope(Compiler* c, int line) {
    c->scope_depth--;
    while (c->local_count > 0 && c->locals[c->local_count - 1].depth > c->scope_depth) {
        if (c->locals[c->local_count - 1].is_captured) {
            emit_byte(c, OP_CLOSE_UPVALUE, line);
        } else {
            emit_byte(c, OP_POP, line);
        }
        c->local_count--;
    }
}

static void pop_locals_to_depth(Compiler* c, int target_depth, int line) {
    for (int i = c->local_count - 1; i >= 0 && c->locals[i].depth > target_depth; i--) {
        if (c->locals[i].is_captured) {
            emit_byte(c, OP_CLOSE_UPVALUE, line);
        } else {
            emit_byte(c, OP_POP, line);
        }
    }
}

static int add_local(Compiler* c, const char* name, size_t length, bool is_const, int line) {
    if (c->local_count >= (int)JUST_MAX_LOCALS) {
        compile_error(c, line, "Too many local variables in function.");
        return 0;
    }
    int slot = c->local_count++;
    Local* local = &c->locals[slot];
    local->name = name;
    local->length = length;
    local->depth = c->scope_depth;
    local->is_const = is_const;
    local->is_captured = false;
    return slot;
}

static int resolve_local(Compiler* c, const char* name, size_t length, bool* out_const) {
    for (int i = c->local_count - 1; i >= 1; i--) {
        if (ident_equals(c->locals[i].name, c->locals[i].length, name, length)) {
            if (out_const != nullptr) {
                *out_const = c->locals[i].is_const;
            }
            return i;
        }
    }
    return -1;
}

static int add_upvalue(Compiler* c, uint8_t index, bool is_local, bool is_const, int line) {
    uint16_t count = c->function->upvalue_count;
    for (uint16_t i = 0; i < count; i++) {
        Upvalue* uv = &c->upvalues[i];
        if (uv->index == index && uv->is_local == is_local) {
            return (int)i;
        }
    }
    if (count >= JUST_MAX_UPVALUES) {
        compile_error(c, line, "Too many closure upvalues in function.");
        return 0;
    }
    c->upvalues[count].is_local = is_local;
    c->upvalues[count].index = index;
    c->upvalues[count].is_const = is_const;
    return (int)(c->function->upvalue_count++);
}

static int resolve_upvalue(Compiler* c, const char* name, size_t length, bool* out_const, int line) {
    if (c->enclosing == nullptr) {
        return -1;
    }

    bool is_const = false;
    int local = resolve_local(c->enclosing, name, length, &is_const);
    if (local != -1) {
        c->enclosing->locals[local].is_captured = true;
        if (out_const != nullptr) {
            *out_const = is_const;
        }
        return add_upvalue(c, (uint8_t)local, true, is_const, line);
    }

    int upvalue = resolve_upvalue(c->enclosing, name, length, &is_const, line);
    if (upvalue != -1) {
        if (out_const != nullptr) {
            *out_const = is_const;
        }
        return add_upvalue(c, (uint8_t)upvalue, false, is_const, line);
    }

    return -1;
}

static ModuleSym* find_module_sym(ModuleState* mod, const char* name, size_t length) {
    for (size_t i = 0; i < mod->sym_count; i++) {
        if (ident_equals(mod->syms[i].name, mod->syms[i].length, name, length)) {
            return &mod->syms[i];
        }
    }
    return nullptr;
}

static ModuleSym* declare_module_sym(Compiler* c, const char* name, size_t length, bool is_const, bool is_public, int line) {
    ModuleSym* existing = find_module_sym(c->module, name, length);
    if (existing != nullptr) {
        if (existing->is_const) {
            compile_error(c, line, "Cannot reassign const variable.");
            return existing;
        }
        if (is_const) existing->is_const = true;
        if (is_public) existing->is_public = true;
        return existing;
    }
    if (c->module->sym_count >= JUST_MAX_MODULE_SYMS) {
        compile_error(c, line, "Too many module-level symbols.");
        return nullptr;
    }
    ModuleSym* sym = &c->module->syms[c->module->sym_count++];
    sym->name = name;
    sym->length = length;
    sym->is_const = is_const;
    sym->is_public = is_public;
    return sym;
}

static void emit_get_var(Compiler* c, const char* name, size_t length, int line) {
    int slot = resolve_local(c, name, length, nullptr);
    if (slot != -1) {
        emit_bytes(c, OP_GET_LOCAL, (uint8_t)slot, line);
        return;
    }
    int uv = resolve_upvalue(c, name, length, nullptr, line);
    if (uv != -1) {
        emit_bytes(c, OP_GET_UPVALUE, (uint8_t)uv, line);
        return;
    }
    uint8_t name_const = identifier_constant(c, name, length, line);
    emit_bytes(c, OP_GET_MODULE, name_const, line);
}

static void compile_expr(Compiler* c, const JustExpr* expr);
static void compile_call_expr(Compiler* c, const JustExpr* expr, uint8_t expected_results);
static void compile_stmt(Compiler* c, const JustStmt* stmt);
static void compile_block_body(Compiler* c, const JustStmt* block);

static void compile_function_body(
    Compiler* parent,
    JustObjString* name,
    const JustIdent* params,
    size_t param_count,
    const JustStmt* body,
    int line
) {
    Compiler fn_comp;
    compiler_init(&fn_comp, parent, parent->module, false, name);
    fn_comp.function->arity = (uint8_t)param_count;

    begin_scope(&fn_comp);
    for (size_t i = 0; i < param_count; i++) {
        (void)add_local(&fn_comp, params[i].name, params[i].length, false, params[i].line);
    }

    compile_block_body(&fn_comp, body);

    // Implicit `return` (returns nil) if control reaches end of function.
    emit_bytes(&fn_comp, OP_RETURN, 0, line);

    JustObjFunction* fn = fn_comp.function;
    uint8_t fn_const = make_constant(parent, JUST_OBJ(fn), line);
    emit_bytes(parent, OP_CLOSURE, fn_const, line);
    for (uint16_t i = 0; i < fn->upvalue_count; i++) {
        emit_byte(parent, fn_comp.upvalues[i].is_local ? 1u : 0u, line);
        emit_byte(parent, fn_comp.upvalues[i].index, line);
    }
}

static JustOpCode compound_op_to_bytecode(JustTokenType op) {
    switch (op) {
        case TOK_PLUS_EQUAL:            return OP_ADD;
        case TOK_MINUS_EQUAL:           return OP_SUB;
        case TOK_STAR_EQUAL:            return OP_MUL;
        case TOK_SLASH_EQUAL:           return OP_DIV;
        case TOK_PERCENT_EQUAL:         return OP_MOD;
        case TOK_DOT_DOT_EQUAL:         return OP_CONCAT;
        case TOK_AMP_EQUAL:             return OP_BAND;
        case TOK_PIPE_EQUAL:            return OP_BOR;
        case TOK_CARET_EQUAL:           return OP_BXOR;
        case TOK_LESS_LESS_EQUAL:       return OP_SHL;
        case TOK_GREATER_GREATER_EQUAL: return OP_SHR;
        default:                        return OP_ADD;
    }
}

// Assigns the value currently on top of the stack to `ident` (no-`let` rules).
// If `keep_value` is true, leaves the assigned value on top of the stack (expression mode).
static void emit_store_var(
    Compiler* c,
    const JustIdent* ident,
    uint8_t modifiers,
    bool keep_value,
    int line
) {
    bool is_public   = (modifiers & JUST_MOD_PUBLIC) != 0;
    bool is_local    = (modifiers & JUST_MOD_LOCAL) != 0;
    bool is_const    = (modifiers & JUST_MOD_CONST) != 0;
    bool is_readonly = (modifiers & JUST_MOD_READONLY) != 0;

    if (is_public && (!c->is_top_level || c->scope_depth > 0)) {
        compile_error(c, line, "'public' is only allowed at module top-level.");
        return;
    }

    if (is_readonly) {
        emit_byte(c, OP_MAKE_READONLY, line);
    }

    // 1. Explicit `local` modifier: always creates a new local in current scope.
    if (is_local) {
        if (c->is_top_level && c->scope_depth == 0) {
            // Top-level `local` is still file-private module variable.
            (void)declare_module_sym(c, ident->name, ident->length, is_const, false, line);
            uint8_t name_const = identifier_constant(c, ident->name, ident->length, line);
            emit_bytes(c, OP_SET_MODULE, name_const, line);
            if (!keep_value) emit_byte(c, OP_POP, line);
            return;
        }
        // Check duplicate local in exact same depth.
        for (int i = c->local_count - 1; i >= 1 && c->locals[i].depth == c->scope_depth; i--) {
            if (ident_equals(c->locals[i].name, c->locals[i].length, ident->name, ident->length)) {
                if (c->locals[i].is_const) {
                    compile_error(c, line, "Cannot redeclare const local variable in same scope.");
                    return;
                }
                c->locals[i].is_const = is_const;
                emit_bytes(c, OP_SET_LOCAL, (uint8_t)i, line);
                if (!keep_value) emit_byte(c, OP_POP, line);
                return;
            }
        }
        (void)add_local(c, ident->name, ident->length, is_const, line);
        // Value is already sitting in the new local's stack slot!
        if (keep_value) {
            emit_byte(c, OP_DUP, line);
        }
        return;
    }

    // 2. Top-level module scope (scope_depth == 0 in script):
    if (c->is_top_level && c->scope_depth == 0) {
        (void)declare_module_sym(c, ident->name, ident->length, is_const, is_public, line);
        uint8_t name_const = identifier_constant(c, ident->name, ident->length, line);
        emit_bytes(c, OP_SET_MODULE, name_const, line);
        if (is_public) {
            emit_bytes(c, OP_EXPORT_PUBLIC, name_const, line);
        }
        if (!keep_value) emit_byte(c, OP_POP, line);
        return;
    }

    // 3. Inside a function or nested block with NO `local` modifier:
    //    If `const` or `readonly` was explicitly written, declare a new local in current scope.
    if (is_const || is_readonly) {
        (void)add_local(c, ident->name, ident->length, is_const, line);
        if (keep_value) {
            emit_byte(c, OP_DUP, line);
        }
        return;
    }

    // 4. Plain `x = expr` inside function/block:
    //    Resolve existing local -> upvalue -> module symbol; otherwise create new local!
    bool target_const = false;
    int slot = resolve_local(c, ident->name, ident->length, &target_const);
    if (slot != -1) {
        if (target_const) {
            compile_error(c, line, "Cannot reassign const variable.");
            return;
        }
        emit_bytes(c, OP_SET_LOCAL, (uint8_t)slot, line);
        if (!keep_value) emit_byte(c, OP_POP, line);
        return;
    }

    int uv = resolve_upvalue(c, ident->name, ident->length, &target_const, line);
    if (uv != -1) {
        if (target_const) {
            compile_error(c, line, "Cannot reassign const variable.");
            return;
        }
        emit_bytes(c, OP_SET_UPVALUE, (uint8_t)uv, line);
        if (!keep_value) emit_byte(c, OP_POP, line);
        return;
    }

    ModuleSym* mod_sym = find_module_sym(c->module, ident->name, ident->length);
    if (mod_sym != nullptr) {
        if (mod_sym->is_const) {
            compile_error(c, line, "Cannot reassign const variable.");
            return;
        }
        uint8_t name_const = identifier_constant(c, ident->name, ident->length, line);
        emit_bytes(c, OP_SET_MODULE, name_const, line);
        if (!keep_value) emit_byte(c, OP_POP, line);
        return;
    }

    // Not found anywhere -> declare new local in current scope!
    (void)add_local(c, ident->name, ident->length, false, line);
    if (keep_value) {
        emit_byte(c, OP_DUP, line);
    }
}

static void compile_call_expr(Compiler* c, const JustExpr* expr, uint8_t expected_results) {
    compile_expr(c, expr->as.call.callee);
    for (size_t i = 0; i < expr->as.call.arg_count; i++) {
        compile_expr(c, expr->as.call.args[i]);
    }
    emit_byte(c, OP_CALL, expr->line);
    emit_byte(c, (uint8_t)expr->as.call.arg_count, expr->line);
    emit_byte(c, expected_results, expr->line);
}

static void compile_match_expr(Compiler* c, const JustExpr* expr) {
    compile_expr(c, expr->as.match_expr.subject);

    size_t end_jumps[128];
    size_t end_jump_count = 0;
    bool has_wildcard = false;

    for (size_t i = 0; i < expr->as.match_expr.arm_count; i++) {
        const JustMatchArm* arm = &expr->as.match_expr.arms[i];
        if (arm->is_wildcard) {
            has_wildcard = true;
            emit_byte(c, OP_POP, arm->line); // pop subject
            if (arm->body_block != nullptr) {
                begin_scope(c);
                compile_block_body(c, arm->body_block);
                end_scope(c, arm->line);
                emit_byte(c, OP_NIL, arm->line);
            } else {
                compile_expr(c, arm->body_expr);
            }
            if (end_jump_count < 128) {
                end_jumps[end_jump_count++] = emit_jump(c, OP_JUMP, arm->line);
            }
            break;
        }

        size_t body_jumps[32];
        size_t body_jump_count = 0;
        for (size_t j = 0; j < arm->pattern_count; j++) {
            emit_byte(c, OP_DUP, arm->line);
            compile_expr(c, arm->patterns[j]);
            emit_byte(c, OP_EQUAL, arm->line);
            if (body_jump_count < 32) {
                body_jumps[body_jump_count++] = emit_jump(c, OP_JUMP_IF_TRUE, arm->line);
            }
            emit_byte(c, OP_POP, arm->line);
        }

        size_t skip_arm = emit_jump(c, OP_JUMP, arm->line);

        for (size_t j = 0; j < body_jump_count; j++) {
            patch_jump(c, body_jumps[j], arm->line);
        }
        emit_byte(c, OP_POP, arm->line); // pop `true` from OP_EQUAL
        emit_byte(c, OP_POP, arm->line); // pop subject

        if (arm->body_block != nullptr) {
            begin_scope(c);
            compile_block_body(c, arm->body_block);
            end_scope(c, arm->line);
            emit_byte(c, OP_NIL, arm->line);
        } else {
            compile_expr(c, arm->body_expr);
        }

        if (end_jump_count < 128) {
            end_jumps[end_jump_count++] = emit_jump(c, OP_JUMP, arm->line);
        }

        patch_jump(c, skip_arm, arm->line);
    }

    if (!has_wildcard) {
        emit_byte(c, OP_POP, expr->line); // pop subject
        emit_byte(c, OP_NIL, expr->line); // default result when no arm matches
    }

    for (size_t i = 0; i < end_jump_count; i++) {
        patch_jump(c, end_jumps[i], expr->line);
    }
}

static void compile_expr(Compiler* c, const JustExpr* expr) {
    if (expr == nullptr || c->module->result.had_error) {
        return;
    }

    switch (expr->kind) {
        case EXPR_NIL:
            emit_byte(c, OP_NIL, expr->line);
            break;

        case EXPR_BOOL:
            emit_byte(c, expr->as.boolean ? OP_TRUE : OP_FALSE, expr->line);
            break;

        case EXPR_NUMBER:
            just_chunk_write_constant(c->module->heap, current_chunk(c), JUST_NUMBER(expr->as.number), expr->line);
            break;

        case EXPR_STRING: {
            JustObjString* str = just_string_copy(c->module->heap, expr->as.string.chars, expr->as.string.length);
            just_chunk_write_constant(c->module->heap, current_chunk(c), JUST_OBJ(str), expr->line);
            break;
        }

        case EXPR_IDENT:
            emit_get_var(c, expr->as.ident.name, expr->as.ident.length, expr->line);
            break;

        case EXPR_UNARY:
            compile_expr(c, expr->as.unary.operand);
            switch (expr->as.unary.op) {
                case TOK_MINUS: emit_byte(c, OP_NEGATE, expr->line); break;
                case TOK_BANG:  emit_byte(c, OP_NOT, expr->line); break;
                case TOK_TILDE: emit_byte(c, OP_BNOT, expr->line); break;
                case TOK_HASH:  emit_byte(c, OP_LEN, expr->line); break;
                default:
                    compile_error(c, expr->line, "Unsupported unary operator.");
                    break;
            }
            break;

        case EXPR_BINARY:
            compile_expr(c, expr->as.binary.left);
            compile_expr(c, expr->as.binary.right);
            switch (expr->as.binary.op) {
                case TOK_PLUS:            emit_byte(c, OP_ADD, expr->line); break;
                case TOK_MINUS:           emit_byte(c, OP_SUB, expr->line); break;
                case TOK_STAR:            emit_byte(c, OP_MUL, expr->line); break;
                case TOK_SLASH:           emit_byte(c, OP_DIV, expr->line); break;
                case TOK_PERCENT:         emit_byte(c, OP_MOD, expr->line); break;
                case TOK_DOT_DOT:         emit_byte(c, OP_CONCAT, expr->line); break;
                case TOK_AMP:             emit_byte(c, OP_BAND, expr->line); break;
                case TOK_PIPE:            emit_byte(c, OP_BOR, expr->line); break;
                case TOK_CARET:           emit_byte(c, OP_BXOR, expr->line); break;
                case TOK_LESS_LESS:       emit_byte(c, OP_SHL, expr->line); break;
                case TOK_GREATER_GREATER: emit_byte(c, OP_SHR, expr->line); break;
                case TOK_EQUAL_EQUAL:     emit_byte(c, OP_EQUAL, expr->line); break;
                case TOK_BANG_EQUAL:      emit_byte(c, OP_NOT_EQUAL, expr->line); break;
                case TOK_LESS:            emit_byte(c, OP_LESS, expr->line); break;
                case TOK_LESS_EQUAL:      emit_byte(c, OP_LESS_EQUAL, expr->line); break;
                case TOK_GREATER:         emit_byte(c, OP_GREATER, expr->line); break;
                case TOK_GREATER_EQUAL:   emit_byte(c, OP_GREATER_EQUAL, expr->line); break;
                default:
                    compile_error(c, expr->line, "Unsupported binary operator.");
                    break;
            }
            break;

        case EXPR_LOGICAL: {
            compile_expr(c, expr->as.logical.left);
            JustOpCode jump_op = (expr->as.logical.op == TOK_AMP_AMP)
                ? OP_JUMP_IF_FALSE
                : OP_JUMP_IF_TRUE;
            size_t end_jump = emit_jump(c, jump_op, expr->line);
            emit_byte(c, OP_POP, expr->line);
            compile_expr(c, expr->as.logical.right);
            patch_jump(c, end_jump, expr->line);
            break;
        }

        case EXPR_TERNARY: {
            compile_expr(c, expr->as.ternary.condition);
            size_t else_jump = emit_jump(c, OP_JUMP_IF_FALSE, expr->line);
            emit_byte(c, OP_POP, expr->line);
            compile_expr(c, expr->as.ternary.then_branch);
            size_t end_jump = emit_jump(c, OP_JUMP, expr->line);
            patch_jump(c, else_jump, expr->line);
            emit_byte(c, OP_POP, expr->line);
            compile_expr(c, expr->as.ternary.else_branch);
            patch_jump(c, end_jump, expr->line);
            break;
        }

        case EXPR_ASSIGN: {
            const JustIdent* target = &expr->as.assign.target;
            if (expr->as.assign.op == TOK_EQUAL) {
                compile_expr(c, expr->as.assign.value);
                emit_store_var(c, target, JUST_MOD_NONE, true, expr->line);
            } else {
                // Compound assignment: target = target <op> value
                emit_get_var(c, target->name, target->length, expr->line);
                compile_expr(c, expr->as.assign.value);
                emit_byte(c, compound_op_to_bytecode(expr->as.assign.op), expr->line);
                emit_store_var(c, target, JUST_MOD_NONE, true, expr->line);
            }
            break;
        }

        case EXPR_CALL:
            compile_call_expr(c, expr, 1);
            break;

        case EXPR_FUNCTION:
            compile_function_body(
                c,
                nullptr,
                expr->as.function.params,
                expr->as.function.param_count,
                expr->as.function.body,
                expr->line
            );
            break;

        case EXPR_MATCH:
            compile_match_expr(c, expr);
            break;

        case EXPR_TABLE_LITERAL:
            emit_byte(c, OP_NEW_TABLE, expr->line);
            for (size_t i = 0; i < expr->as.table_lit.field_count; i++) {
                compile_expr(c, expr->as.table_lit.fields[i].key);
                compile_expr(c, expr->as.table_lit.fields[i].value);
                emit_byte(c, OP_INIT_FIELD, expr->line);
            }
            break;

        case EXPR_INDEX:
            compile_expr(c, expr->as.index_expr.object);
            compile_expr(c, expr->as.index_expr.key);
            emit_byte(c, OP_GET_TABLE, expr->line);
            break;

        case EXPR_SET_INDEX:
            compile_expr(c, expr->as.set_index.object);
            compile_expr(c, expr->as.set_index.key);
            if (expr->as.set_index.op == TOK_EQUAL) {
                compile_expr(c, expr->as.set_index.value);
                emit_byte(c, OP_SET_TABLE, expr->line);
            } else {
                // t[k] <op>= v without re-evaluating t or k
                emit_byte(c, OP_DUP2, expr->line);
                emit_byte(c, OP_GET_TABLE, expr->line);
                compile_expr(c, expr->as.set_index.value);
                emit_byte(c, compound_op_to_bytecode(expr->as.set_index.op), expr->line);
                emit_byte(c, OP_SET_TABLE, expr->line);
            }
            break;
    }
}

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
            compile_call_expr(c, val, needed);
        } else {
            compile_expr(c, val);
        }
    }

    // Pad with nil if fewer values than names (and last expr wasn't a multi-return call).
    size_t produced = n_vals;
    if (n_vals > 0 && n_vals < n_names && stmt->as.var_decl.values[n_vals - 1]->kind == EXPR_CALL) {
        produced = n_names;
    }
    while (produced < n_names) {
        emit_byte(c, OP_NIL, stmt->line);
        produced++;
    }
    while (produced > n_names) {
        emit_byte(c, OP_POP, stmt->line);
        produced--;
    }

    // Single variable declaration can bind directly (especially for new locals).
    if (n_names == 1) {
        emit_store_var(c, &stmt->as.var_decl.names[0], mods, false, stmt->line);
        return;
    }

    // Multi-variable declaration/assignment: values are on stack [v0, v1, ..., v_{k-1}].
    // If declaring new locals (e.g. `local a, b = 1, 2`), bind slots in forward order!
    bool is_local_decl = (mods & (JUST_MOD_LOCAL | JUST_MOD_CONST | JUST_MOD_READONLY)) != 0 &&
                         (!c->is_top_level || c->scope_depth > 0);
    if (is_local_decl) {
        bool is_const = (mods & JUST_MOD_CONST) != 0;
        for (size_t i = 0; i < n_names; i++) {
            (void)add_local(c, stmt->as.var_decl.names[i].name, stmt->as.var_decl.names[i].length, is_const, stmt->line);
        }
        return;
    }

    // Otherwise assign in reverse order (top of stack is last name).
    for (size_t i = n_names; i > 0; i--) {
        emit_store_var(c, &stmt->as.var_decl.names[i - 1], mods, false, stmt->line);
    }
}

static void compile_block_body(Compiler* c, const JustStmt* block) {
    for (const JustStmt* s = block->as.block.head; s != nullptr; s = s->next) {
        compile_stmt(c, s);
        if (c->module->result.had_error) {
            break;
        }
    }
}

static void compile_stmt(Compiler* c, const JustStmt* stmt) {
    if (stmt == nullptr || c->module->result.had_error) {
        return;
    }

    switch (stmt->kind) {
        case STMT_EXPR:
            if (stmt->as.expr->kind == EXPR_ASSIGN && stmt->as.expr->as.assign.op == TOK_EQUAL) {
                compile_expr(c, stmt->as.expr->as.assign.value);
                emit_store_var(c, &stmt->as.expr->as.assign.target, JUST_MOD_NONE, false, stmt->line);
            } else {
                compile_expr(c, stmt->as.expr);
                emit_byte(c, OP_POP, stmt->line);
            }
            break;

        case STMT_BLOCK:
            begin_scope(c);
            compile_block_body(c, stmt);
            end_scope(c, stmt->line);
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
                compile_error(c, stmt->line, "'public' is only allowed at module top-level.");
                return;
            }

            // Pre-declare the function binding before compiling body so recursion works!
            bool bound_as_local = false;
            int local_slot = -1;
            if (!c->is_top_level || c->scope_depth > 0) {
                emit_byte(c, OP_NIL, stmt->line);
                local_slot = add_local(c, name->name, name->length, is_const, stmt->line);
                bound_as_local = true;
            } else {
                (void)declare_module_sym(c, name->name, name->length, is_const, is_public, stmt->line);
            }

            JustObjString* fn_name = just_string_copy(c->module->heap, name->name, name->length);
            compile_function_body(
                c,
                fn_name,
                stmt->as.function_decl.params,
                stmt->as.function_decl.param_count,
                stmt->as.function_decl.body,
                stmt->line
            );

            if (bound_as_local) {
                emit_bytes(c, OP_SET_LOCAL, (uint8_t)local_slot, stmt->line);
                emit_byte(c, OP_POP, stmt->line);
            } else {
                uint8_t name_const = identifier_constant(c, name->name, name->length, stmt->line);
                emit_bytes(c, OP_SET_MODULE, name_const, stmt->line);
                if (is_public) {
                    emit_bytes(c, OP_EXPORT_PUBLIC, name_const, stmt->line);
                }
                emit_byte(c, OP_POP, stmt->line);
            }
            break;
        }

        case STMT_IF: {
            compile_expr(c, stmt->as.if_stmt.condition);
            size_t then_jump = emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            emit_byte(c, OP_POP, stmt->line);
            compile_stmt(c, stmt->as.if_stmt.then_branch);

            size_t else_jump = emit_jump(c, OP_JUMP, stmt->line);
            patch_jump(c, then_jump, stmt->line);
            emit_byte(c, OP_POP, stmt->line);

            if (stmt->as.if_stmt.else_branch != nullptr) {
                compile_stmt(c, stmt->as.if_stmt.else_branch);
            }
            patch_jump(c, else_jump, stmt->line);
            break;
        }

        case STMT_WHILE: {
            size_t loop_start = current_chunk(c)->count;
            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = true,
                .continue_target = loop_start,
            };
            c->loop = &loop;

            compile_expr(c, stmt->as.while_stmt.condition);
            size_t exit_jump = emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            emit_byte(c, OP_POP, stmt->line);

            compile_stmt(c, stmt->as.while_stmt.body);
            emit_loop(c, loop_start, stmt->line);

            patch_jump(c, exit_jump, stmt->line);
            emit_byte(c, OP_POP, stmt->line);

            for (size_t i = 0; i < loop.break_count; i++) {
                patch_jump(c, loop.break_jumps[i], stmt->line);
            }
            c->loop = loop.enclosing;
            break;
        }

        case STMT_DO_WHILE: {
            size_t loop_start = current_chunk(c)->count;
            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = false,
            };
            c->loop = &loop;

            compile_stmt(c, stmt->as.do_while_stmt.body);

            for (size_t i = 0; i < loop.continue_count; i++) {
                patch_jump(c, loop.continue_jumps[i], stmt->line);
            }

            compile_expr(c, stmt->as.do_while_stmt.condition);
            size_t exit_jump = emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
            emit_byte(c, OP_POP, stmt->line);
            emit_loop(c, loop_start, stmt->line);

            patch_jump(c, exit_jump, stmt->line);
            emit_byte(c, OP_POP, stmt->line);

            for (size_t i = 0; i < loop.break_count; i++) {
                patch_jump(c, loop.break_jumps[i], stmt->line);
            }
            c->loop = loop.enclosing;
            break;
        }

        case STMT_FOR: {
            begin_scope(c);
            if (stmt->as.for_stmt.init != nullptr) {
                compile_stmt(c, stmt->as.for_stmt.init);
            }

            size_t loop_start = current_chunk(c)->count;
            size_t exit_jump = 0;
            bool has_cond = stmt->as.for_stmt.condition != nullptr;
            if (has_cond) {
                compile_expr(c, stmt->as.for_stmt.condition);
                exit_jump = emit_jump(c, OP_JUMP_IF_FALSE, stmt->line);
                emit_byte(c, OP_POP, stmt->line);
            }

            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = (stmt->as.for_stmt.increment == nullptr),
                .continue_target = loop_start,
            };
            c->loop = &loop;

            compile_stmt(c, stmt->as.for_stmt.body);

            for (size_t i = 0; i < loop.continue_count; i++) {
                patch_jump(c, loop.continue_jumps[i], stmt->line);
            }

            if (stmt->as.for_stmt.increment != nullptr) {
                compile_expr(c, stmt->as.for_stmt.increment);
                emit_byte(c, OP_POP, stmt->line);
            }

            emit_loop(c, loop_start, stmt->line);

            if (has_cond) {
                patch_jump(c, exit_jump, stmt->line);
                emit_byte(c, OP_POP, stmt->line);
            }

            for (size_t i = 0; i < loop.break_count; i++) {
                patch_jump(c, loop.break_jumps[i], stmt->line);
            }

            c->loop = loop.enclosing;
            end_scope(c, stmt->line);
            break;
        }

        case STMT_FOR_IN: {
            begin_scope(c);
            // Hidden iterator function local.
            compile_expr(c, stmt->as.for_in_stmt.iterator);
            int iter_slot = add_local(c, "(iter)", 6, true, stmt->line);

            size_t loop_start = current_chunk(c)->count;

            begin_scope(c);
            // Call iterator() expecting `var_count` results.
            emit_bytes(c, OP_GET_LOCAL, (uint8_t)iter_slot, stmt->line);
            emit_byte(c, OP_CALL, stmt->line);
            emit_byte(c, 0, stmt->line);
            emit_byte(c, (uint8_t)stmt->as.for_in_stmt.var_count, stmt->line);

            int first_var_slot = -1;
            for (size_t i = 0; i < stmt->as.for_in_stmt.var_count; i++) {
                int s = add_local(
                    c,
                    stmt->as.for_in_stmt.vars[i].name,
                    stmt->as.for_in_stmt.vars[i].length,
                    false,
                    stmt->as.for_in_stmt.vars[i].line
                );
                if (i == 0) first_var_slot = s;
            }

            // Stop when first loop variable is nil.
            emit_bytes(c, OP_GET_LOCAL, (uint8_t)first_var_slot, stmt->line);
            emit_byte(c, OP_NIL, stmt->line);
            emit_byte(c, OP_EQUAL, stmt->line);
            size_t exit_jump = emit_jump(c, OP_JUMP_IF_TRUE, stmt->line);
            emit_byte(c, OP_POP, stmt->line);

            LoopContext loop = {
                .enclosing = c->loop,
                .scope_depth = c->scope_depth,
                .has_continue_target = false,
            };
            c->loop = &loop;

            compile_stmt(c, stmt->as.for_in_stmt.body);

            for (size_t i = 0; i < loop.continue_count; i++) {
                patch_jump(c, loop.continue_jumps[i], stmt->line);
            }

            end_scope(c, stmt->line);
            emit_loop(c, loop_start, stmt->line);

            patch_jump(c, exit_jump, stmt->line);
            emit_byte(c, OP_POP, stmt->line);
            // Pop loop variables on normal exit.
            for (size_t i = 0; i < stmt->as.for_in_stmt.var_count; i++) {
                emit_byte(c, OP_POP, stmt->line);
            }

            for (size_t i = 0; i < loop.break_count; i++) {
                patch_jump(c, loop.break_jumps[i], stmt->line);
            }

            c->loop = loop.enclosing;
            end_scope(c, stmt->line);
            break;
        }

        case STMT_BREAK: {
            if (c->loop == nullptr) {
                compile_error(c, stmt->line, "'break' can only be used inside a loop.");
                return;
            }
            pop_locals_to_depth(c, c->loop->scope_depth, stmt->line);
            if (c->loop->break_count >= JUST_MAX_LOOP_JUMPS) {
                compile_error(c, stmt->line, "Too many 'break' statements in loop.");
                return;
            }
            c->loop->break_jumps[c->loop->break_count++] = emit_jump(c, OP_JUMP, stmt->line);
            break;
        }

        case STMT_CONTINUE: {
            if (c->loop == nullptr) {
                compile_error(c, stmt->line, "'continue' can only be used inside a loop.");
                return;
            }
            pop_locals_to_depth(c, c->loop->scope_depth, stmt->line);
            if (c->loop->has_continue_target) {
                emit_loop(c, c->loop->continue_target, stmt->line);
            } else {
                if (c->loop->continue_count >= JUST_MAX_LOOP_JUMPS) {
                    compile_error(c, stmt->line, "Too many 'continue' statements in loop.");
                    return;
                }
                c->loop->continue_jumps[c->loop->continue_count++] = emit_jump(c, OP_JUMP, stmt->line);
            }
            break;
        }

        case STMT_RETURN: {
            size_t count = stmt->as.return_stmt.value_count;
            for (size_t i = 0; i < count; i++) {
                compile_expr(c, stmt->as.return_stmt.values[i]);
            }
            emit_bytes(c, OP_RETURN, (uint8_t)count, stmt->line);
            break;
        }
    }
}

JustCompileResult just_compile_program(
    JustHeap* heap,
    const JustProgram* program,
    JustObjFunction** out_function
) {
    heap->gc_suppress_depth++;

    ModuleState mod = {
        .heap = heap,
        .sym_count = 0,
        .result = { .had_error = false, .error_message = {0} },
    };

    Compiler top;
    compiler_init(&top, nullptr, &mod, true, nullptr);

    if (program->head == nullptr) {
        emit_bytes(&top, OP_RETURN, 0, 1);
    } else {
        for (const JustStmt* stmt = program->head; stmt != nullptr; stmt = stmt->next) {
            bool is_last = (stmt->next == nullptr);
            // Preserve REPL/expression evaluation ergonomics: if the final statement is an
            // expression (not a bare assignment), return its value from the top-level script.
            if (is_last && stmt->kind == STMT_EXPR &&
                !(stmt->as.expr->kind == EXPR_ASSIGN && stmt->as.expr->as.assign.op == TOK_EQUAL)) {
                compile_expr(&top, stmt->as.expr);
                emit_bytes(&top, OP_RETURN, 1, stmt->line);
                goto done;
            }
            compile_stmt(&top, stmt);
            if (mod.result.had_error) {
                break;
            }
        }
        int last_line = program->tail != nullptr ? program->tail->line : 1;
        emit_bytes(&top, OP_RETURN, 0, last_line);
    }

done:
    if (out_function != nullptr) {
        *out_function = top.function;
    }
    heap->gc_suppress_depth--;
    return mod.result;
}
