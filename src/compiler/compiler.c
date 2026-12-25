#include "compiler_internal.h"

#include <stdio.h>

void just_comp_error(Compiler* c, int line, const char* message) {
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


void just_comp_emit_byte(Compiler* c, uint8_t byte, int line) {
    just_chunk_write(c->module->heap, just_comp_chunk(c), byte, line);
}

void just_comp_emit_bytes(Compiler* c, uint8_t b1, uint8_t b2, int line) {
    just_comp_emit_byte(c, b1, line);
    just_comp_emit_byte(c, b2, line);
}

uint8_t just_comp_make_constant(Compiler* c, JustValue value, int line) {
    size_t idx = just_chunk_add_constant(c->module->heap, just_comp_chunk(c), value);
    if (idx > UINT8_MAX) {
        just_comp_error(c, line, "Too many constants in one function (max 256).");
        return 0;
    }
    return (uint8_t)idx;
}

uint8_t just_comp_ident_constant(Compiler* c, const char* name, size_t length, int line) {
    JustObjString* str = just_string_copy(c->module->heap, name, length);
    return just_comp_make_constant(c, JUST_OBJ(str), line);
}

size_t just_comp_emit_jump(Compiler* c, JustOpCode op, int line) {
    just_comp_emit_byte(c, op, line);
    just_comp_emit_byte(c, 0xffu, line);
    just_comp_emit_byte(c, 0xffu, line);
    return just_comp_chunk(c)->count - 2;
}

void just_comp_patch_jump(Compiler* c, size_t offset, int line) {
    size_t jump = just_comp_chunk(c)->count - offset - 2;
    if (jump > UINT16_MAX) {
        just_comp_error(c, line, "Jump offset too large.");
        return;
    }
    just_comp_chunk(c)->code[offset] = (uint8_t)((jump >> 8) & 0xffu);
    just_comp_chunk(c)->code[offset + 1] = (uint8_t)(jump & 0xffu);
}

void just_comp_emit_loop(Compiler* c, size_t loop_start, int line) {
    just_comp_emit_byte(c, OP_LOOP, line);
    size_t offset = just_comp_chunk(c)->count - loop_start + 2;
    if (offset > UINT16_MAX) {
        just_comp_error(c, line, "Loop body too large.");
        return;
    }
    just_comp_emit_byte(c, (uint8_t)((offset >> 8) & 0xffu), line);
    just_comp_emit_byte(c, (uint8_t)(offset & 0xffu), line);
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

void just_comp_begin_scope(Compiler* c) {
    c->scope_depth++;
}

void just_comp_end_scope(Compiler* c, int line) {
    c->scope_depth--;
    while (c->local_count > 0 && c->locals[c->local_count - 1].depth > c->scope_depth) {
        if (c->locals[c->local_count - 1].is_captured) {
            just_comp_emit_byte(c, OP_CLOSE_UPVALUE, line);
        } else {
            just_comp_emit_byte(c, OP_POP, line);
        }
        c->local_count--;
    }
}

void just_comp_pop_locals_to_depth(Compiler* c, int target_depth, int line) {
    for (int i = c->local_count - 1; i >= 0 && c->locals[i].depth > target_depth; i--) {
        if (c->locals[i].is_captured) {
            just_comp_emit_byte(c, OP_CLOSE_UPVALUE, line);
        } else {
            just_comp_emit_byte(c, OP_POP, line);
        }
    }
}

int just_comp_add_local(Compiler* c, const char* name, size_t length, bool is_const, int line) {
    if (c->local_count >= (int)JUST_MAX_LOCALS) {
        just_comp_error(c, line, "Too many local variables in function.");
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
        if (just_comp_ident_eq(c->locals[i].name, c->locals[i].length, name, length)) {
            if (out_const != nullptr) {
                *out_const = c->locals[i].is_const;
            }
            return i;
        }
    }
    return -1;
}

int just_comp_resolve_local_current_depth(Compiler* c, const char* name, size_t length) {
    for (int i = c->local_count - 1; i >= 1 && c->locals[i].depth == c->scope_depth; i--) {
        if (just_comp_ident_eq(c->locals[i].name, c->locals[i].length, name, length)) {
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
        just_comp_error(c, line, "Too many closure upvalues in function.");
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

ModuleSym* just_comp_find_module_sym(ModuleState* mod, const char* name, size_t length) {
    for (size_t i = 0; i < mod->sym_count; i++) {
        if (just_comp_ident_eq(mod->syms[i].name, mod->syms[i].length, name, length)) {
            return &mod->syms[i];
        }
    }
    return nullptr;
}

ModuleSym* just_comp_declare_module_sym(Compiler* c, const char* name, size_t length, bool is_const, bool is_public, int line) {
    ModuleSym* existing = just_comp_find_module_sym(c->module, name, length);
    if (existing != nullptr) {
        if (existing->is_const) {
            just_comp_error(c, line, "Cannot reassign const variable.");
            return existing;
        }
        if (is_const) existing->is_const = true;
        if (is_public) existing->is_public = true;
        return existing;
    }
    if (c->module->sym_count >= JUST_MAX_MODULE_SYMS) {
        just_comp_error(c, line, "Too many module-level symbols.");
        return nullptr;
    }
    ModuleSym* sym = &c->module->syms[c->module->sym_count++];
    sym->name = name;
    sym->length = length;
    sym->is_const = is_const;
    sym->is_public = is_public;
    return sym;
}

void just_comp_emit_get_var(Compiler* c, const char* name, size_t length, int line) {
    int slot = resolve_local(c, name, length, nullptr);
    if (slot != -1) {
        just_comp_emit_bytes(c, OP_GET_LOCAL, (uint8_t)slot, line);
        return;
    }
    int uv = resolve_upvalue(c, name, length, nullptr, line);
    if (uv != -1) {
        just_comp_emit_bytes(c, OP_GET_UPVALUE, (uint8_t)uv, line);
        return;
    }
    uint8_t name_const = just_comp_ident_constant(c, name, length, line);
    just_comp_emit_bytes(c, OP_GET_MODULE, name_const, line);
}


void just_comp_function_body(
    Compiler* parent,
    JustObjString* name,
    const JustParam* params,
    size_t param_count,
    bool is_variadic,
    const JustStmt* body,
    int line
) {
    Compiler fn_comp;
    compiler_init(&fn_comp, parent, parent->module, false, name);
    fn_comp.function->arity = (uint8_t)param_count;
    fn_comp.function->is_variadic = is_variadic;

    if (param_count > 0) {
        JustHeap* heap = parent->module->heap;
        heap->gc_suppress_depth++;
        fn_comp.function->param_names = JUST_ALLOCATE(heap, JustObjString*, param_count);
        for (size_t i = 0; i < param_count; i++) {
            fn_comp.function->param_names[i] =
                just_string_copy(heap, params[i].name.name, params[i].name.length);
        }
        heap->gc_suppress_depth--;
    }

    just_comp_begin_scope(&fn_comp);
    for (size_t i = 0; i < param_count; i++) {
        (void)just_comp_add_local(&fn_comp, params[i].name.name, params[i].name.length, false, params[i].name.line);
    }

    // Evaluate default expressions for any omitted (`nil`) parameters in declaration order.
    for (size_t i = 0; i < param_count; i++) {
        if (params[i].default_expr != nullptr) {
            fn_comp.function->has_defaults = true;
            uint8_t slot = (uint8_t)(i + 1);
            int pline = params[i].name.line;
            just_comp_emit_bytes(&fn_comp, OP_GET_LOCAL, slot, pline);
            just_comp_emit_byte(&fn_comp, OP_NIL, pline);
            just_comp_emit_byte(&fn_comp, OP_EQUAL, pline);
            size_t skip = just_comp_emit_jump(&fn_comp, OP_JUMP_IF_FALSE, pline);
            just_comp_emit_byte(&fn_comp, OP_POP, pline);
            just_comp_expr(&fn_comp, params[i].default_expr);
            just_comp_emit_bytes(&fn_comp, OP_SET_LOCAL, slot, pline);
            just_comp_patch_jump(&fn_comp, skip, pline);
            just_comp_emit_byte(&fn_comp, OP_POP, pline);
        }
    }

    just_comp_block_body(&fn_comp, body);

    // Implicit `return` (returns nil) if control reaches end of function.
    just_comp_emit_bytes(&fn_comp, OP_RETURN, 0, line);

    JustObjFunction* fn = fn_comp.function;
    uint8_t fn_const = just_comp_make_constant(parent, JUST_OBJ(fn), line);
    just_comp_emit_bytes(parent, OP_CLOSURE, fn_const, line);
    for (uint16_t i = 0; i < fn->upvalue_count; i++) {
        just_comp_emit_byte(parent, fn_comp.upvalues[i].is_local ? 1u : 0u, line);
        just_comp_emit_byte(parent, fn_comp.upvalues[i].index, line);
    }
}

JustOpCode just_comp_compound_op(JustTokenType op) {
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
void just_comp_emit_store_var(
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
        just_comp_error(c, line, "'public' is only allowed at module top-level.");
        return;
    }

    if (is_readonly) {
        just_comp_emit_byte(c, OP_MAKE_READONLY, line);
    }

    // 1. Explicit `local` modifier: always creates a new local in current scope.
    if (is_local) {
        if (c->is_top_level && c->scope_depth == 0) {
            // Top-level `local` is still file-private module variable.
            (void)just_comp_declare_module_sym(c, ident->name, ident->length, is_const, false, line);
            uint8_t name_const = just_comp_ident_constant(c, ident->name, ident->length, line);
            just_comp_emit_bytes(c, OP_SET_MODULE, name_const, line);
            if (!keep_value) just_comp_emit_byte(c, OP_POP, line);
            return;
        }
        // Check duplicate local in exact same depth.
        for (int i = c->local_count - 1; i >= 1 && c->locals[i].depth == c->scope_depth; i--) {
            if (just_comp_ident_eq(c->locals[i].name, c->locals[i].length, ident->name, ident->length)) {
                if (c->locals[i].is_const) {
                    just_comp_error(c, line, "Cannot redeclare const local variable in same scope.");
                    return;
                }
                c->locals[i].is_const = is_const;
                just_comp_emit_bytes(c, OP_SET_LOCAL, (uint8_t)i, line);
                if (!keep_value) just_comp_emit_byte(c, OP_POP, line);
                return;
            }
        }
        (void)just_comp_add_local(c, ident->name, ident->length, is_const, line);
        // Value is already sitting in the new local's stack slot!
        if (keep_value) {
            just_comp_emit_byte(c, OP_DUP, line);
        }
        return;
    }

    // 2. Top-level module scope (scope_depth == 0 in script):
    if (c->is_top_level && c->scope_depth == 0) {
        (void)just_comp_declare_module_sym(c, ident->name, ident->length, is_const, is_public, line);
        uint8_t name_const = just_comp_ident_constant(c, ident->name, ident->length, line);
        just_comp_emit_bytes(c, OP_SET_MODULE, name_const, line);
        if (is_public) {
            just_comp_emit_bytes(c, OP_EXPORT_PUBLIC, name_const, line);
        }
        if (!keep_value) just_comp_emit_byte(c, OP_POP, line);
        return;
    }

    // 3. Inside a function or nested block with NO `local` modifier:
    //    If `const` or `readonly` was explicitly written, declare a new local in current scope.
    if (is_const || is_readonly) {
        (void)just_comp_add_local(c, ident->name, ident->length, is_const, line);
        if (keep_value) {
            just_comp_emit_byte(c, OP_DUP, line);
        }
        return;
    }

    // 4. Plain `x = expr` inside function/block:
    //    Resolve existing local -> upvalue -> module symbol; otherwise create new local!
    bool target_const = false;
    int slot = resolve_local(c, ident->name, ident->length, &target_const);
    if (slot != -1) {
        if (target_const) {
            just_comp_error(c, line, "Cannot reassign const variable.");
            return;
        }
        just_comp_emit_bytes(c, OP_SET_LOCAL, (uint8_t)slot, line);
        if (!keep_value) just_comp_emit_byte(c, OP_POP, line);
        return;
    }

    int uv = resolve_upvalue(c, ident->name, ident->length, &target_const, line);
    if (uv != -1) {
        if (target_const) {
            just_comp_error(c, line, "Cannot reassign const variable.");
            return;
        }
        just_comp_emit_bytes(c, OP_SET_UPVALUE, (uint8_t)uv, line);
        if (!keep_value) just_comp_emit_byte(c, OP_POP, line);
        return;
    }

    ModuleSym* mod_sym = just_comp_find_module_sym(c->module, ident->name, ident->length);
    if (mod_sym != nullptr) {
        if (mod_sym->is_const) {
            just_comp_error(c, line, "Cannot reassign const variable.");
            return;
        }
        uint8_t name_const = just_comp_ident_constant(c, ident->name, ident->length, line);
        just_comp_emit_bytes(c, OP_SET_MODULE, name_const, line);
        if (!keep_value) just_comp_emit_byte(c, OP_POP, line);
        return;
    }

    // Not found anywhere -> declare new local in current scope!
    (void)just_comp_add_local(c, ident->name, ident->length, false, line);
    if (keep_value) {
        just_comp_emit_byte(c, OP_DUP, line);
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
        just_comp_emit_bytes(&top, OP_RETURN, 0, 1);
    } else {
        for (const JustStmt* stmt = program->head; stmt != nullptr; stmt = stmt->next) {
            bool is_last = (stmt->next == nullptr);
            // Preserve REPL/expression evaluation ergonomics: if the final statement is an
            // expression (not a bare assignment), return its value from the top-level script.
            if (is_last && stmt->kind == STMT_EXPR &&
                !(stmt->as.expr->kind == EXPR_ASSIGN && stmt->as.expr->as.assign.op == TOK_EQUAL)) {
                just_comp_expr(&top, stmt->as.expr);
                just_comp_emit_bytes(&top, OP_RETURN, 1, stmt->line);
                goto done;
            }
            just_comp_stmt(&top, stmt);
            if (mod.result.had_error) {
                break;
            }
        }
        int last_line = program->tail != nullptr ? program->tail->line : 1;
        just_comp_emit_bytes(&top, OP_RETURN, 0, last_line);
    }

done:
    if (out_function != nullptr) {
        *out_function = top.function;
    }
    heap->gc_suppress_depth--;
    return mod.result;
}
