#ifndef JUST_COMPILER_INTERNAL_H
#define JUST_COMPILER_INTERNAL_H

#include "compiler.h"

#include <string.h>

enum : size_t {
    JUST_MAX_LOCALS      = 256,
    JUST_MAX_UPVALUES    = 256,
    JUST_MAX_MODULE_SYMS = 512,
    JUST_MAX_LOOP_JUMPS  = 128,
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
    JustObjString* source_name;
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

static inline JustChunk* just_comp_chunk(Compiler* c) {
    return &c->function->chunk;
}

static inline bool just_comp_ident_eq(const char* a, size_t alen, const char* b, size_t blen) {
    return alen == blen && memcmp(a, b, alen) == 0;
}

// Core compiler & scope helpers (compiler.c)
void just_comp_error(Compiler* c, int line, const char* message);
void just_comp_emit_byte(Compiler* c, uint8_t byte, int line);
void just_comp_emit_bytes(Compiler* c, uint8_t b1, uint8_t b2, int line);
uint8_t just_comp_make_constant(Compiler* c, JustValue value, int line);
uint8_t just_comp_ident_constant(Compiler* c, const char* name, size_t length, int line);
size_t just_comp_emit_jump(Compiler* c, JustOpCode op, int line);
void just_comp_patch_jump(Compiler* c, size_t offset, int line);
void just_comp_emit_loop(Compiler* c, size_t loop_start, int line);

void just_comp_begin_scope(Compiler* c);
void just_comp_end_scope(Compiler* c, int line);
void just_comp_pop_locals_to_depth(Compiler* c, int target_depth, int line);
int just_comp_add_local(Compiler* c, const char* name, size_t length, bool is_const, int line);
int just_comp_resolve_local_current_depth(Compiler* c, const char* name, size_t length);
ModuleSym* just_comp_find_module_sym(ModuleState* mod, const char* name, size_t length);
ModuleSym* just_comp_declare_module_sym(
    Compiler* c,
    const char* name,
    size_t length,
    bool is_const,
    bool is_public,
    int line
);
void just_comp_emit_get_var(Compiler* c, const char* name, size_t length, int line);
void just_comp_emit_store_var(
    Compiler* c,
    const JustIdent* ident,
    uint8_t modifiers,
    bool is_decl,
    bool keep_value,
    int line
);
JustOpCode just_comp_compound_op(JustTokenType op);
void just_comp_function_body(
    Compiler* parent,
    JustObjString* name,
    const JustParam* params,
    size_t param_count,
    bool is_variadic,
    const JustStmt* body,
    int line
);

// Expression & statement compilers (compiler_expr.c, compiler_stmt.c)
void just_comp_call_expr(Compiler* c, const JustExpr* expr, uint8_t expected_results);
void just_comp_expr(Compiler* c, const JustExpr* expr);
void just_comp_block_body(Compiler* c, const JustStmt* block);
void just_comp_stmt(Compiler* c, const JustStmt* stmt);

#endif // JUST_COMPILER_INTERNAL_H
