#define _POSIX_C_SOURCE 200809L

#include "analyzer.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "arena.h"
#include "ast.h"
#include "parser.h"
#include "path_utils.h"

static char* dup_str(const char* s, size_t len) {
    char* out = (char*)malloc(len + 1);
    if (out == nullptr) return nullptr;
    if (len > 0) memcpy(out, s, len);
    out[len] = '\0';
    return out;
}

static bool is_builtin_name(const char* name, size_t len) {
    static const char* const builtins[] = {
        "print", "type", "typeof", "tostring", "tonumber",
        "assert", "error", "pcall", "xpcall", "require",
        "setmetatable", "getmetatable", "rawget", "rawset",
        "rawequal", "pairs", "ipairs", "collectgarbage",
    };
    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
        if (strlen(builtins[i]) == len && memcmp(builtins[i], name, len) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_std_module(const char* subname) {
    static const char* const stds[] = {
        "math", "string", "table", "io", "os", "json", "coroutine", "task", "debug",
    };
    for (size_t i = 0; i < sizeof(stds) / sizeof(stds[0]); i++) {
        if (strcmp(stds[i], subname) == 0) {
            return true;
        }
    }
    return false;
}

void just_analysis_init(JustAnalysisResult* res) {
    memset(res, 0, sizeof(*res));
}

void just_analysis_free(JustAnalysisResult* res) {
    free(res->diags);
    for (size_t i = 0; i < res->symbol_count; i++) {
        free(res->symbols[i].name);
        for (size_t j = 0; j < res->symbols[i].field_count; j++) {
            free(res->symbols[i].fields[j]);
        }
        free(res->symbols[i].fields);
        free(res->symbols[i].metatable_name);
        free(res->symbols[i].type_hint);
    }
    free(res->symbols);
    memset(res, 0, sizeof(*res));
}

static void add_diag(JustAnalysisResult* res, JustDiagSeverity sev, int line, const char* fmt, ...) {
    if (res->diag_count >= res->diag_capacity) {
        size_t new_cap = res->diag_capacity < 16 ? 16 : res->diag_capacity * 2;
        JustDiagnostic* nd = (JustDiagnostic*)realloc(res->diags, sizeof(JustDiagnostic) * new_cap);
        if (nd == nullptr) return;
        res->diags = nd;
        res->diag_capacity = new_cap;
    }
    JustDiagnostic* d = &res->diags[res->diag_count++];
    d->severity = sev;
    d->line = line > 0 ? line : 1;
    va_list args;
    va_start(args, fmt);
    vsnprintf(d->message, sizeof(d->message), fmt, args);
    va_end(args);
    if (sev == JUST_DIAG_ERROR) {
        res->error_count++;
    } else {
        res->warning_count++;
    }
}

static void symbol_add_field(JustAnalyzedSymbol* sym, const char* field, size_t len) {
    if (sym == nullptr || field == nullptr || len == 0) return;
    for (size_t i = 0; i < sym->field_count; i++) {
        if (strlen(sym->fields[i]) == len && memcmp(sym->fields[i], field, len) == 0) {
            return;
        }
    }
    if (sym->field_count >= sym->field_capacity) {
        size_t new_cap = sym->field_capacity < 8 ? 8 : sym->field_capacity * 2;
        char** nf = (char**)realloc(sym->fields, sizeof(char*) * new_cap);
        if (nf == nullptr) return;
        sym->fields = nf;
        sym->field_capacity = new_cap;
    }
    sym->fields[sym->field_count++] = dup_str(field, len);
}

typedef struct {
    JustAnalysisResult* res;
    const char* file_path;
    const char* project_root;
    int scope_depth;
    int loop_depth;
    // Active scope stack indices into res->symbols[]
    size_t* active;
    size_t active_count;
    size_t active_capacity;
} Analyzer;

static size_t analyzer_add_symbol(
    Analyzer* a,
    const char* name,
    size_t len,
    JustSymbolKind kind,
    uint8_t modifiers,
    int line
) {
    JustAnalysisResult* res = a->res;
    if (res->symbol_count >= res->symbol_capacity) {
        size_t new_cap = res->symbol_capacity < 32 ? 32 : res->symbol_capacity * 2;
        JustAnalyzedSymbol* ns = (JustAnalyzedSymbol*)realloc(
            res->symbols, sizeof(JustAnalyzedSymbol) * new_cap
        );
        if (ns == nullptr) return SIZE_MAX;
        res->symbols = ns;
        res->symbol_capacity = new_cap;
    }
    size_t idx = res->symbol_count++;
    JustAnalyzedSymbol* sym = &res->symbols[idx];
    memset(sym, 0, sizeof(*sym));
    sym->name = dup_str(name, len);
    sym->kind = kind;
    sym->modifiers = modifiers;
    sym->line = line;
    sym->scope_depth = a->scope_depth;
    sym->is_readonly_table = (modifiers & JUST_MOD_READONLY) != 0;

    if (a->active_count >= a->active_capacity) {
        size_t new_cap = a->active_capacity < 32 ? 32 : a->active_capacity * 2;
        size_t* na = (size_t*)realloc(a->active, sizeof(size_t) * new_cap);
        if (na == nullptr) return idx;
        a->active = na;
        a->active_capacity = new_cap;
    }
    a->active[a->active_count++] = idx;
    return idx;
}

static size_t analyzer_resolve(const Analyzer* a, const char* name, size_t len) {
    for (size_t i = a->active_count; i > 0; i--) {
        size_t idx = a->active[i - 1];
        const JustAnalyzedSymbol* sym = &a->res->symbols[idx];
        if (sym->name != nullptr && strlen(sym->name) == len && memcmp(sym->name, name, len) == 0) {
            return idx;
        }
    }
    return SIZE_MAX;
}

static size_t analyzer_find_in_current_scope(const Analyzer* a, const char* name, size_t len) {
    for (size_t i = a->active_count; i > 0; i--) {
        size_t idx = a->active[i - 1];
        const JustAnalyzedSymbol* sym = &a->res->symbols[idx];
        if (sym->scope_depth < a->scope_depth) {
            break;
        }
        if (sym->name != nullptr && strlen(sym->name) == len && memcmp(sym->name, name, len) == 0) {
            return idx;
        }
    }
    return SIZE_MAX;
}

static void analyzer_begin_scope(Analyzer* a) {
    a->scope_depth++;
}

static void analyzer_end_scope(Analyzer* a) {
    while (a->active_count > 0) {
        size_t idx = a->active[a->active_count - 1];
        JustAnalyzedSymbol* sym = &a->res->symbols[idx];
        if (sym->scope_depth < a->scope_depth) {
            break;
        }
        a->active_count--;
        // Report unused local variables (skip _, params, and public exports).
        if (a->scope_depth > 0 &&
            sym->kind == JUST_SYM_VARIABLE &&
            sym->ref_count == 0 &&
            (sym->modifiers & JUST_MOD_PUBLIC) == 0 &&
            sym->name != nullptr &&
            !(sym->name[0] == '_' && sym->name[1] == '\0')) {
            add_diag(a->res, JUST_DIAG_WARNING, sym->line, "Unused variable '%s'.", sym->name);
        }
    }
    a->scope_depth--;
}

static void check_require_specifier(Analyzer* a, const char* spec, size_t len, int line) {
    if (len == 0 || len >= 512) return;
    char buf[512];
    memcpy(buf, spec, len);
    buf[len] = '\0';

    if (strncmp(buf, "std/", 4) == 0) {
        if (!is_std_module(buf + 4)) {
            add_diag(a->res, JUST_DIAG_ERROR, line, "Unknown standard module '%s'.", buf);
        }
        return;
    }

    if (a->file_path == nullptr && a->project_root == nullptr) {
        return; // In-memory snippet without filesystem context
    }

    char dir_buf[1024] = ".";
    if (a->file_path != nullptr) {
        just_path_extract_dirname(a->file_path, dir_buf, sizeof(dir_buf));
    }
    const char* root = a->project_root != nullptr ? a->project_root : dir_buf;

    char candidate[1024];
    if (strncmp(buf, "./", 2) == 0 || strncmp(buf, "../", 3) == 0) {
        snprintf(candidate, sizeof(candidate), "%s/%s.jus", dir_buf, buf);
        if (just_path_is_file(candidate)) return;
        snprintf(candidate, sizeof(candidate), "%s/%s/init.jus", dir_buf, buf);
        if (just_path_is_file(candidate)) return;
        add_diag(a->res, JUST_DIAG_ERROR, line, "Cannot resolve module '%s'.", buf);
    } else if (strncmp(buf, "self/", 5) == 0) {
        snprintf(candidate, sizeof(candidate), "%s/%s.jus", root, buf + 5);
        if (just_path_is_file(candidate)) return;
        snprintf(candidate, sizeof(candidate), "%s/%s/init.jus", root, buf + 5);
        if (just_path_is_file(candidate)) return;
        add_diag(a->res, JUST_DIAG_ERROR, line, "Cannot resolve module '%s'.", buf);
    }
}

static void infer_shape_from_expr(Analyzer* a, size_t sym_idx, const JustExpr* expr) {
    if (sym_idx == SIZE_MAX || expr == nullptr) return;
    JustAnalyzedSymbol* sym = &a->res->symbols[sym_idx];

    switch (expr->kind) {
        case EXPR_NUMBER:
            free(sym->type_hint);
            sym->type_hint = dup_str("number", 6);
            break;
        case EXPR_STRING:
            free(sym->type_hint);
            sym->type_hint = dup_str("string", 6);
            break;
        case EXPR_BOOL:
            free(sym->type_hint);
            sym->type_hint = dup_str("boolean", 7);
            break;
        case EXPR_FUNCTION:
            free(sym->type_hint);
            sym->type_hint = dup_str("function", 8);
            break;
        case EXPR_TABLE_LITERAL:
            free(sym->type_hint);
            sym->type_hint = dup_str("table", 5);
            for (size_t i = 0; i < expr->as.table_lit.field_count; i++) {
                const JustTableField* f = &expr->as.table_lit.fields[i];
                if (!f->is_spread && f->key != nullptr && f->key->kind == EXPR_STRING) {
                    symbol_add_field(sym, f->key->as.string.chars, f->key->as.string.length);
                    if (f->key->as.string.length == 6 &&
                        memcmp(f->key->as.string.chars, "__type", 6) == 0 &&
                        f->value != nullptr && f->value->kind == EXPR_STRING) {
                        free(sym->type_hint);
                        sym->type_hint = dup_str(f->value->as.string.chars, f->value->as.string.length);
                    }
                }
            }
            break;
        case EXPR_CALL:
            // Track setmetatable(tbl, mt)
            if (expr->as.call.callee != nullptr &&
                expr->as.call.callee->kind == EXPR_IDENT &&
                expr->as.call.callee->as.ident.length == 12 &&
                memcmp(expr->as.call.callee->as.ident.name, "setmetatable", 12) == 0 &&
                expr->as.call.arg_count >= 2) {
                const JustExpr* t_arg = expr->as.call.args[0].value;
                const JustExpr* mt_arg = expr->as.call.args[1].value;
                if (t_arg != nullptr && t_arg->kind == EXPR_TABLE_LITERAL) {
                    infer_shape_from_expr(a, sym_idx, t_arg);
                }
                if (mt_arg != nullptr && mt_arg->kind == EXPR_IDENT) {
                    free(sym->metatable_name);
                    sym->metatable_name = dup_str(mt_arg->as.ident.name, mt_arg->as.ident.length);
                }
            }
            break;
        default:
            break;
    }
}

static void analyze_stmt(Analyzer* a, const JustStmt* stmt);
static void analyze_expr(Analyzer* a, const JustExpr* expr);

static void analyze_function_body(
    Analyzer* a,
    const JustParam* params,
    size_t param_count,
    const JustStmt* body
) {
    analyzer_begin_scope(a);
    for (size_t i = 0; i < param_count; i++) {
        if (params[i].default_expr != nullptr) {
            analyze_expr(a, params[i].default_expr);
        }
        (void)analyzer_add_symbol(
            a,
            params[i].name.name,
            params[i].name.length,
            JUST_SYM_PARAM,
            JUST_MOD_NONE,
            params[i].name.line
        );
    }
    int saved_loop = a->loop_depth;
    a->loop_depth = 0;
    if (body != nullptr && body->kind == STMT_BLOCK) {
        for (const JustStmt* s = body->as.block.head; s != nullptr; s = s->next) {
            analyze_stmt(a, s);
        }
    } else if (body != nullptr) {
        analyze_stmt(a, body);
    }
    a->loop_depth = saved_loop;
    analyzer_end_scope(a);
}

static void analyze_expr(Analyzer* a, const JustExpr* expr) {
    if (expr == nullptr) return;
    switch (expr->kind) {
        case EXPR_NIL:
        case EXPR_BOOL:
        case EXPR_NUMBER:
        case EXPR_STRING:
            break;
        case EXPR_IDENT: {
            size_t idx = analyzer_resolve(a, expr->as.ident.name, expr->as.ident.length);
            if (idx != SIZE_MAX) {
                a->res->symbols[idx].ref_count++;
            } else if (!is_builtin_name(expr->as.ident.name, expr->as.ident.length)) {
                add_diag(
                    a->res,
                    JUST_DIAG_ERROR,
                    expr->line,
                    "Undefined variable '%.*s'.",
                    (int)expr->as.ident.length,
                    expr->as.ident.name
                );
            }
            break;
        }
        case EXPR_UNARY:
            analyze_expr(a, expr->as.unary.operand);
            break;
        case EXPR_BINARY:
            analyze_expr(a, expr->as.binary.left);
            analyze_expr(a, expr->as.binary.right);
            break;
        case EXPR_LOGICAL:
            analyze_expr(a, expr->as.logical.left);
            analyze_expr(a, expr->as.logical.right);
            break;
        case EXPR_TERNARY:
            analyze_expr(a, expr->as.ternary.condition);
            analyze_expr(a, expr->as.ternary.then_branch);
            analyze_expr(a, expr->as.ternary.else_branch);
            break;
        case EXPR_ASSIGN: {
            analyze_expr(a, expr->as.assign.value);
            size_t idx = analyzer_resolve(a, expr->as.assign.target.name, expr->as.assign.target.length);
            if (idx == SIZE_MAX) {
                add_diag(
                    a->res,
                    JUST_DIAG_ERROR,
                    expr->line,
                    "Undefined variable '%.*s' (use ':=' to declare).",
                    (int)expr->as.assign.target.length,
                    expr->as.assign.target.name
                );
            } else {
                JustAnalyzedSymbol* sym = &a->res->symbols[idx];
                sym->ref_count++;
                if ((sym->modifiers & JUST_MOD_CONST) != 0) {
                    add_diag(
                        a->res,
                        JUST_DIAG_ERROR,
                        expr->line,
                        "Cannot reassign const variable '%s'.",
                        sym->name
                    );
                }
            }
            break;
        }
        case EXPR_CALL: {
            analyze_expr(a, expr->as.call.callee);
            for (size_t i = 0; i < expr->as.call.arg_count; i++) {
                analyze_expr(a, expr->as.call.args[i].value);
            }
            // Validate require("...") literal paths
            if (expr->as.call.callee != nullptr &&
                expr->as.call.callee->kind == EXPR_IDENT &&
                expr->as.call.callee->as.ident.length == 7 &&
                memcmp(expr->as.call.callee->as.ident.name, "require", 7) == 0 &&
                expr->as.call.arg_count >= 1 &&
                expr->as.call.args[0].value != nullptr &&
                expr->as.call.args[0].value->kind == EXPR_STRING) {
                check_require_specifier(
                    a,
                    expr->as.call.args[0].value->as.string.chars,
                    expr->as.call.args[0].value->as.string.length,
                    expr->line
                );
            }
            break;
        }
        case EXPR_FUNCTION:
            analyze_function_body(
                a,
                expr->as.function.params,
                expr->as.function.param_count,
                expr->as.function.body
            );
            break;
        case EXPR_MATCH:
            analyze_expr(a, expr->as.match_expr.subject);
            for (size_t i = 0; i < expr->as.match_expr.arm_count; i++) {
                const JustMatchArm* arm = &expr->as.match_expr.arms[i];
                for (size_t p = 0; p < arm->pattern_count; p++) {
                    analyze_expr(a, arm->patterns[p]);
                }
                if (arm->body_expr != nullptr) {
                    analyze_expr(a, arm->body_expr);
                }
                if (arm->body_block != nullptr) {
                    analyze_stmt(a, arm->body_block);
                }
            }
            break;
        case EXPR_TABLE_LITERAL:
            for (size_t i = 0; i < expr->as.table_lit.field_count; i++) {
                analyze_expr(a, expr->as.table_lit.fields[i].key);
                analyze_expr(a, expr->as.table_lit.fields[i].value);
            }
            break;
        case EXPR_INDEX:
            analyze_expr(a, expr->as.index_expr.object);
            analyze_expr(a, expr->as.index_expr.key);
            break;
        case EXPR_SET_INDEX: {
            analyze_expr(a, expr->as.set_index.object);
            analyze_expr(a, expr->as.set_index.key);
            analyze_expr(a, expr->as.set_index.value);
            if (expr->as.set_index.object != nullptr &&
                expr->as.set_index.object->kind == EXPR_IDENT) {
                size_t idx = analyzer_resolve(
                    a,
                    expr->as.set_index.object->as.ident.name,
                    expr->as.set_index.object->as.ident.length
                );
                if (idx != SIZE_MAX) {
                    JustAnalyzedSymbol* sym = &a->res->symbols[idx];
                    if (sym->is_readonly_table) {
                        add_diag(
                            a->res,
                            JUST_DIAG_ERROR,
                            expr->line,
                            "Cannot mutate readonly table '%s'.",
                            sym->name
                        );
                    } else if (expr->as.set_index.key != nullptr &&
                               expr->as.set_index.key->kind == EXPR_STRING) {
                        symbol_add_field(
                            sym,
                            expr->as.set_index.key->as.string.chars,
                            expr->as.set_index.key->as.string.length
                        );
                        if (expr->as.set_index.key->as.string.length == 6 &&
                            memcmp(expr->as.set_index.key->as.string.chars, "__type", 6) == 0 &&
                            expr->as.set_index.value != nullptr &&
                            expr->as.set_index.value->kind == EXPR_STRING) {
                            free(sym->type_hint);
                            sym->type_hint = dup_str(
                                expr->as.set_index.value->as.string.chars,
                                expr->as.set_index.value->as.string.length
                            );
                        }
                    }
                }
            }
            break;
        }
    }
}

static void analyze_stmt(Analyzer* a, const JustStmt* stmt) {
    if (stmt == nullptr) return;
    switch (stmt->kind) {
        case STMT_EXPR:
            analyze_expr(a, stmt->as.expr);
            break;
        case STMT_BLOCK:
            analyzer_begin_scope(a);
            for (const JustStmt* s = stmt->as.block.head; s != nullptr; s = s->next) {
                analyze_stmt(a, s);
            }
            analyzer_end_scope(a);
            break;
        case STMT_VAR_DECL: {
            uint8_t mods = stmt->as.var_decl.modifiers;
            if ((mods & JUST_MOD_PUBLIC) && a->scope_depth > 0) {
                add_diag(a->res, JUST_DIAG_ERROR, stmt->line, "'public' is only allowed at module top-level.");
            }
            for (size_t i = 0; i < stmt->as.var_decl.value_count; i++) {
                analyze_expr(a, stmt->as.var_decl.values[i]);
            }
            for (size_t i = 0; i < stmt->as.var_decl.name_count; i++) {
                const JustIdent* id = &stmt->as.var_decl.names[i];
                bool is_blank = (id->length == 1 && id->name[0] == '_');
                if (stmt->as.var_decl.is_decl) {
                    if (!is_blank && analyzer_find_in_current_scope(a, id->name, id->length) != SIZE_MAX) {
                        add_diag(
                            a->res,
                            JUST_DIAG_ERROR,
                            id->line,
                            "Variable '%.*s' is already declared in this scope.",
                            (int)id->length,
                            id->name
                        );
                        continue;
                    }
                    size_t sym_idx = analyzer_add_symbol(a, id->name, id->length, JUST_SYM_VARIABLE, mods, id->line);
                    if (i < stmt->as.var_decl.value_count) {
                        infer_shape_from_expr(a, sym_idx, stmt->as.var_decl.values[i]);
                    }
                } else {
                    size_t idx = analyzer_resolve(a, id->name, id->length);
                    if (idx == SIZE_MAX) {
                        add_diag(
                            a->res,
                            JUST_DIAG_ERROR,
                            id->line,
                            "Undefined variable '%.*s' (use ':=' to declare).",
                            (int)id->length,
                            id->name
                        );
                    } else {
                        JustAnalyzedSymbol* sym = &a->res->symbols[idx];
                        sym->ref_count++;
                        if ((sym->modifiers & JUST_MOD_CONST) != 0) {
                            add_diag(a->res, JUST_DIAG_ERROR, id->line, "Cannot reassign const variable '%s'.", sym->name);
                        }
                    }
                }
            }
            break;
        }
        case STMT_FUNCTION: {
            uint8_t mods = stmt->as.function_decl.modifiers;
            if ((mods & JUST_MOD_READONLY) != 0) {
                add_diag(a->res, JUST_DIAG_ERROR, stmt->line, "'readonly' cannot be applied to a function.");
            }
            if ((mods & JUST_MOD_PUBLIC) && a->scope_depth > 0) {
                add_diag(a->res, JUST_DIAG_ERROR, stmt->line, "'public' is only allowed at module top-level.");
            }
            const JustIdent* id = &stmt->as.function_decl.name;
            size_t existing = analyzer_find_in_current_scope(a, id->name, id->length);
            if (existing != SIZE_MAX) {
                if (a->res->symbols[existing].line != id->line &&
                    (a->res->symbols[existing].modifiers & JUST_MOD_CONST) != 0) {
                    add_diag(a->res, JUST_DIAG_ERROR, id->line, "Cannot overload or reassign const function '%s'.", a->res->symbols[existing].name);
                }
            } else {
                size_t sym_idx = analyzer_add_symbol(a, id->name, id->length, JUST_SYM_FUNCTION, mods, id->line);
                if (sym_idx != SIZE_MAX) {
                    a->res->symbols[sym_idx].type_hint = dup_str("function", 8);
                }
            }
            analyze_function_body(
                a,
                stmt->as.function_decl.params,
                stmt->as.function_decl.param_count,
                stmt->as.function_decl.body
            );
            break;
        }
        case STMT_METHOD_DECL: {
            analyze_expr(a, stmt->as.method_decl.target);
            analyze_expr(a, stmt->as.method_decl.key);
            analyze_expr(a, stmt->as.method_decl.fn_expr);
            if (stmt->as.method_decl.target != nullptr &&
                stmt->as.method_decl.target->kind == EXPR_IDENT &&
                stmt->as.method_decl.key != nullptr &&
                stmt->as.method_decl.key->kind == EXPR_STRING) {
                size_t idx = analyzer_resolve(
                    a,
                    stmt->as.method_decl.target->as.ident.name,
                    stmt->as.method_decl.target->as.ident.length
                );
                if (idx != SIZE_MAX) {
                    symbol_add_field(
                        &a->res->symbols[idx],
                        stmt->as.method_decl.key->as.string.chars,
                        stmt->as.method_decl.key->as.string.length
                    );
                }
            }
            break;
        }
        case STMT_ENUM: {
            uint8_t mods = stmt->as.enum_decl.modifiers;
            if ((mods & JUST_MOD_PUBLIC) && a->scope_depth > 0) {
                add_diag(a->res, JUST_DIAG_ERROR, stmt->line, "'public' is only allowed at module top-level.");
            }
            const JustIdent* id = &stmt->as.enum_decl.name;
            size_t sym_idx = analyzer_add_symbol(
                a, id->name, id->length, JUST_SYM_ENUM,
                (uint8_t)(mods | JUST_MOD_CONST | JUST_MOD_READONLY), id->line
            );
            if (sym_idx != SIZE_MAX) {
                a->res->symbols[sym_idx].type_hint = dup_str("Enum", 4);
                a->res->symbols[sym_idx].is_readonly_table = true;
            }
            analyzer_begin_scope(a);
            for (size_t i = 0; i < stmt->as.enum_decl.member_count; i++) {
                const JustEnumMember* m = &stmt->as.enum_decl.members[i];
                if (m->value != nullptr) {
                    analyze_expr(a, m->value);
                }
                if (sym_idx != SIZE_MAX) {
                    symbol_add_field(&a->res->symbols[sym_idx], m->name.name, m->name.length);
                }
                (void)analyzer_add_symbol(a, m->name.name, m->name.length, JUST_SYM_PARAM, JUST_MOD_CONST, m->name.line);
            }
            analyzer_end_scope(a);
            break;
        }
        case STMT_IF:
            analyze_expr(a, stmt->as.if_stmt.condition);
            analyze_stmt(a, stmt->as.if_stmt.then_branch);
            analyze_stmt(a, stmt->as.if_stmt.else_branch);
            break;
        case STMT_WHILE:
            analyze_expr(a, stmt->as.while_stmt.condition);
            a->loop_depth++;
            analyze_stmt(a, stmt->as.while_stmt.body);
            a->loop_depth--;
            break;
        case STMT_DO_WHILE:
            a->loop_depth++;
            analyze_stmt(a, stmt->as.do_while_stmt.body);
            a->loop_depth--;
            analyze_expr(a, stmt->as.do_while_stmt.condition);
            break;
        case STMT_FOR:
            analyze_expr(a, stmt->as.for_stmt.start);
            analyze_expr(a, stmt->as.for_stmt.limit);
            analyze_expr(a, stmt->as.for_stmt.step);
            analyzer_begin_scope(a);
            (void)analyzer_add_symbol(
                a,
                stmt->as.for_stmt.var.name,
                stmt->as.for_stmt.var.length,
                JUST_SYM_PARAM,
                JUST_MOD_NONE,
                stmt->as.for_stmt.var.line
            );
            a->loop_depth++;
            analyze_stmt(a, stmt->as.for_stmt.body);
            a->loop_depth--;
            analyzer_end_scope(a);
            break;
        case STMT_FOR_IN:
            analyze_expr(a, stmt->as.for_in_stmt.iterator);
            analyzer_begin_scope(a);
            for (size_t i = 0; i < stmt->as.for_in_stmt.var_count; i++) {
                (void)analyzer_add_symbol(
                    a,
                    stmt->as.for_in_stmt.vars[i].name,
                    stmt->as.for_in_stmt.vars[i].length,
                    JUST_SYM_PARAM,
                    JUST_MOD_NONE,
                    stmt->as.for_in_stmt.vars[i].line
                );
            }
            a->loop_depth++;
            analyze_stmt(a, stmt->as.for_in_stmt.body);
            a->loop_depth--;
            analyzer_end_scope(a);
            break;
        case STMT_BREAK:
            if (a->loop_depth == 0) {
                add_diag(a->res, JUST_DIAG_ERROR, stmt->line, "'break' used outside of a loop.");
            }
            break;
        case STMT_CONTINUE:
            if (a->loop_depth == 0) {
                add_diag(a->res, JUST_DIAG_ERROR, stmt->line, "'continue' used outside of a loop.");
            }
            break;
        case STMT_RETURN:
            for (size_t i = 0; i < stmt->as.return_stmt.value_count; i++) {
                analyze_expr(a, stmt->as.return_stmt.values[i]);
            }
            break;
    }
}

void just_analyze_source(
    const char* source,
    const char* file_path,
    const char* project_root,
    JustAnalysisResult* out_result
) {
    just_analysis_init(out_result);
    if (source == nullptr) return;

    JustArena arena;
    just_arena_init(&arena, 8192);
    JustProgram program = {0};
    JustParseResult pres = just_parse(source, &arena, &program);

    if (pres.had_error) {
        add_diag(out_result, JUST_DIAG_ERROR, pres.error_line, "%s", pres.error_message);
        just_arena_free(&arena);
        return;
    }

    Analyzer a = {
        .res = out_result,
        .file_path = file_path,
        .project_root = project_root,
        .scope_depth = 0,
        .loop_depth = 0,
    };

    // Pre-pass: register top-level functions so mutual recursion works without false undefined errors.
    for (const JustStmt* s = program.head; s != nullptr; s = s->next) {
        if (s->kind == STMT_FUNCTION) {
            const JustIdent* id = &s->as.function_decl.name;
            if (analyzer_find_in_current_scope(&a, id->name, id->length) == SIZE_MAX) {
                size_t idx = analyzer_add_symbol(
                    &a, id->name, id->length, JUST_SYM_FUNCTION, s->as.function_decl.modifiers, id->line
                );
                if (idx != SIZE_MAX) {
                    out_result->symbols[idx].type_hint = dup_str("function", 8);
                }
            }
        }
    }

    for (const JustStmt* s = program.head; s != nullptr; s = s->next) {
        analyze_stmt(&a, s);
    }

    free(a.active);
    just_arena_free(&arena);
}

const JustAnalyzedSymbol* just_analysis_find_symbol(
    const JustAnalysisResult* res,
    const char* name
) {
    if (res == nullptr || name == nullptr) return nullptr;
    for (size_t i = res->symbol_count; i > 0; i--) {
        const JustAnalyzedSymbol* sym = &res->symbols[i - 1];
        if (sym->name != nullptr && strcmp(sym->name, name) == 0) {
            return sym;
        }
    }
    return nullptr;
}

static char* read_entire_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f == nullptr) return nullptr;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return nullptr;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return nullptr;
    }
    rewind(f);
    char* buf = (char*)malloc((size_t)sz + 1);
    if (buf == nullptr) {
        fclose(f);
        return nullptr;
    }
    size_t nread = fread(buf, 1, (size_t)sz, f);
    buf[nread] = '\0';
    fclose(f);
    return buf;
}

static bool has_jus_extension(const char* name) {
    size_t len = strlen(name);
    return len > 4 && strcmp(name + len - 4, ".jus") == 0;
}

static void check_single_file(
    const char* path,
    const char* project_root,
    size_t* files_checked,
    size_t* total_errors,
    size_t* total_warnings
) {
    char* src = read_entire_file(path);
    if (src == nullptr) {
        fprintf(stderr, "%s:0: [error] Cannot open file.\n", path);
        (*total_errors)++;
        return;
    }
    (*files_checked)++;
    JustAnalysisResult res;
    just_analyze_source(src, path, project_root, &res);
    for (size_t i = 0; i < res.diag_count; i++) {
        const JustDiagnostic* d = &res.diags[i];
        fprintf(
            stderr,
            "%s:%d: [%s] %s\n",
            path,
            d->line,
            d->severity == JUST_DIAG_ERROR ? "error" : "warning",
            d->message
        );
    }
    *total_errors += res.error_count;
    *total_warnings += res.warning_count;
    just_analysis_free(&res);
    free(src);
}

static void check_path_recursive(
    const char* path,
    const char* project_root,
    size_t* files_checked,
    size_t* total_errors,
    size_t* total_warnings
) {
    struct stat st;
    if (stat(path, &st) != 0) {
        fprintf(stderr, "%s:0: [error] Path not found.\n", path);
        (*total_errors)++;
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        DIR* dir = opendir(path);
        if (dir == nullptr) return;
        struct dirent* ent;
        while ((ent = readdir(dir)) != nullptr) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            char child[1024];
            snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
            struct stat cst;
            if (stat(child, &cst) == 0 && S_ISDIR(cst.st_mode)) {
                check_path_recursive(child, project_root, files_checked, total_errors, total_warnings);
            } else if (has_jus_extension(ent->d_name)) {
                check_single_file(child, project_root, files_checked, total_errors, total_warnings);
            }
        }
        closedir(dir);
    } else {
        check_single_file(path, project_root, files_checked, total_errors, total_warnings);
    }
}

int just_cli_check_paths(
    const char* project_root,
    int path_count,
    const char* const* paths
) {
    size_t files_checked = 0;
    size_t total_errors = 0;
    size_t total_warnings = 0;

    for (int i = 0; i < path_count; i++) {
        check_path_recursive(paths[i], project_root, &files_checked, &total_errors, &total_warnings);
    }

    printf(
        "just check: %zu file(s) checked, %zu error(s), %zu warning(s).\n",
        files_checked,
        total_errors,
        total_warnings
    );
    return total_errors == 0 ? 0 : 1;
}
