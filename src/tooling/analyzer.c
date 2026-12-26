#define _POSIX_C_SOURCE 200809L

#include "analyzer.h"

#include <ctype.h>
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

static uint64_t fnv1a_64(const char* s) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char* p = (const unsigned char*)s; *p != '\0'; p++) {
        h ^= (uint64_t)(*p);
        h *= 1099511628211ULL;
    }
    return h;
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
    just_shape_arena_init(&res->shapes);
}

void just_analysis_free(JustAnalysisResult* res) {
    just_shape_arena_free(&res->shapes);
    free(res->diags);
    for (size_t i = 0; i < res->symbol_count; i++) {
        free(res->symbols[i].name);
        free(res->symbols[i].def_file);
    }
    free(res->symbols);
    free(res->incomplete_sites);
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

static void add_incomplete_site(
    JustAnalysisResult* res,
    int line,
    int col,
    bool is_colon,
    JustShapeId receiver_shape
) {
    if (res->incomplete_count >= res->incomplete_capacity) {
        size_t new_cap = res->incomplete_capacity < 8 ? 8 : res->incomplete_capacity * 2;
        JustIncompleteSite* ns = (JustIncompleteSite*)realloc(
            res->incomplete_sites, sizeof(JustIncompleteSite) * new_cap
        );
        if (ns == nullptr) return;
        res->incomplete_sites = ns;
        res->incomplete_capacity = new_cap;
    }
    res->incomplete_sites[res->incomplete_count++] = (JustIncompleteSite){
        .line = line,
        .column = col,
        .is_colon = is_colon,
        .receiver_shape = receiver_shape,
    };
}

typedef struct FuncFrame {
    struct FuncFrame* enclosing;
    JustShapeId return_shape;
    int param_return_index; // -1 if none, >= 0 if returns param[i] directly
    size_t param_start_active;
    size_t param_count;
} FuncFrame;

typedef struct {
    JustAnalysisResult* res;
    const char* file_path;
    const char* project_root;
    int scope_depth;
    int loop_depth;
    int import_depth;
    FuncFrame* fn_frame;
    JustShapeId explicit_return_shape;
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
    int line,
    JustShapeId shape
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
    sym->shape = shape;
    if (a->file_path != nullptr) {
        sym->def_file = dup_str(a->file_path, strlen(a->file_path));
    }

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

static void analyze_source_impl(
    const char* source,
    const char* file_path,
    const char* project_root,
    int import_depth,
    JustAnalysisResult* out_result
);

// Resolves require("...") and returns the module's exported JustShapeId!
static JustShapeId resolve_require_shape(Analyzer* a, const char* spec, size_t len, int line) {
    if (len == 0 || len >= 512) return JUST_SHAPE_UNKNOWN;
    char buf[512];
    memcpy(buf, spec, len);
    buf[len] = '\0';

    if (strncmp(buf, "std/", 4) == 0) {
        if (!is_std_module(buf + 4)) {
            add_diag(a->res, JUST_DIAG_ERROR, line, "Unknown standard module '%s'.", buf);
            return JUST_SHAPE_UNKNOWN;
        }
        return just_shape_build_std_module(&a->res->shapes, buf + 4);
    }

    if (a->file_path == nullptr && a->project_root == nullptr) {
        return JUST_SHAPE_UNKNOWN;
    }

    char dir_buf[1024] = ".";
    if (a->file_path != nullptr) {
        just_path_extract_dirname(a->file_path, dir_buf, sizeof(dir_buf));
    }
    const char* root = a->project_root != nullptr ? a->project_root : dir_buf;

    char resolved[1024] = "";
    bool found = false;
    if (strncmp(buf, "./", 2) == 0 || strncmp(buf, "../", 3) == 0) {
        snprintf(resolved, sizeof(resolved), "%s/%s.jus", dir_buf, buf);
        if (just_path_is_file(resolved)) {
            found = true;
        } else {
            snprintf(resolved, sizeof(resolved), "%s/%s/init.jus", dir_buf, buf);
            found = just_path_is_file(resolved);
        }
        if (!found) {
            add_diag(a->res, JUST_DIAG_ERROR, line, "Cannot resolve module '%s'.", buf);
            return JUST_SHAPE_UNKNOWN;
        }
    } else if (strncmp(buf, "self/", 5) == 0) {
        snprintf(resolved, sizeof(resolved), "%s/%s.jus", root, buf + 5);
        if (just_path_is_file(resolved)) {
            found = true;
        } else {
            snprintf(resolved, sizeof(resolved), "%s/%s/init.jus", root, buf + 5);
            found = just_path_is_file(resolved);
        }
        if (!found) {
            add_diag(a->res, JUST_DIAG_ERROR, line, "Cannot resolve module '%s'.", buf);
            return JUST_SHAPE_UNKNOWN;
        }
    } else {
        // Bare package lookup: <root>/packages/<name>/init.jus or <root>/<name>.jus
        snprintf(resolved, sizeof(resolved), "%s/packages/%s/init.jus", root, buf);
        if (just_path_is_file(resolved)) {
            found = true;
        } else {
            snprintf(resolved, sizeof(resolved), "%s/%s.jus", root, buf);
            found = just_path_is_file(resolved);
        }
    }

    if (!found || a->import_depth >= 4) {
        return JUST_SHAPE_UNKNOWN;
    }

    char* mod_src = read_entire_file(resolved);
    if (mod_src == nullptr) {
        return JUST_SHAPE_UNKNOWN;
    }

    JustAnalysisResult mod_res;
    analyze_source_impl(mod_src, resolved, a->project_root, a->import_depth + 1, &mod_res);
    JustShapeId imported = just_shape_import(&a->res->shapes, &mod_res.shapes, mod_res.exports_shape, 0);
    just_analysis_free(&mod_res);
    free(mod_src);
    return imported;
}

static void analyze_stmt(Analyzer* a, const JustStmt* stmt);
static JustShapeId analyze_expr(Analyzer* a, const JustExpr* expr);

static JustShapeId analyze_function_body(
    Analyzer* a,
    const JustParam* params,
    size_t param_count,
    bool is_variadic,
    const JustStmt* body,
    JustShapeId self_shape
) {
    analyzer_begin_scope(a);
    size_t param_start = a->active_count;
    const char* pnames[64];
    size_t pcount_stored = param_count < 64 ? param_count : 64;

    for (size_t i = 0; i < param_count; i++) {
        JustShapeId pshape = JUST_SHAPE_UNKNOWN;
        if (i == 0 && self_shape != JUST_SHAPE_UNKNOWN &&
            params[i].name.length == 4 && memcmp(params[i].name.name, "self", 4) == 0) {
            pshape = self_shape;
        }
        if (params[i].default_expr != nullptr) {
            JustShapeId def_s = analyze_expr(a, params[i].default_expr);
            if (pshape == JUST_SHAPE_UNKNOWN) pshape = def_s;
        }
        if (i < pcount_stored) {
            pnames[i] = dup_str(params[i].name.name, params[i].name.length);
        }
        (void)analyzer_add_symbol(
            a,
            params[i].name.name,
            params[i].name.length,
            JUST_SYM_PARAM,
            JUST_MOD_NONE,
            params[i].name.line,
            pshape
        );
    }

    FuncFrame frame = {
        .enclosing = a->fn_frame,
        .return_shape = JUST_SHAPE_UNKNOWN,
        .param_return_index = -1,
        .param_start_active = param_start,
        .param_count = param_count,
    };
    a->fn_frame = &frame;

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
    a->fn_frame = frame.enclosing;
    analyzer_end_scope(a);

    JustShapeId fn_shape = just_shape_new_function(
        &a->res->shapes,
        pnames,
        pcount_stored,
        is_variadic,
        frame.return_shape,
        frame.param_return_index
    );
    for (size_t i = 0; i < pcount_stored; i++) {
        free((void*)pnames[i]);
    }
    return fn_shape;
}

static JustShapeId analyze_expr(Analyzer* a, const JustExpr* expr) {
    if (expr == nullptr) return JUST_SHAPE_UNKNOWN;
    switch (expr->kind) {
        case EXPR_NIL:    return a->res->shapes.nil_id;
        case EXPR_BOOL:   return a->res->shapes.bool_id;
        case EXPR_NUMBER: return a->res->shapes.number_id;
        case EXPR_STRING: return a->res->shapes.string_id;
        case EXPR_ERROR:  return JUST_SHAPE_UNKNOWN;

        case EXPR_INCOMPLETE_MEMBER: {
            JustShapeId recv_shape = analyze_expr(a, expr->as.incomplete_member.object);
            add_incomplete_site(
                a->res,
                expr->line,
                expr->as.incomplete_member.column,
                expr->as.incomplete_member.is_colon,
                recv_shape
            );
            return JUST_SHAPE_UNKNOWN;
        }

        case EXPR_IDENT: {
            size_t idx = analyzer_resolve(a, expr->as.ident.name, expr->as.ident.length);
            if (idx != SIZE_MAX) {
                a->res->symbols[idx].ref_count++;
                return a->res->symbols[idx].shape;
            }
            if (!is_builtin_name(expr->as.ident.name, expr->as.ident.length)) {
                add_diag(
                    a->res,
                    JUST_DIAG_ERROR,
                    expr->line,
                    "Undefined variable '%.*s'.",
                    (int)expr->as.ident.length,
                    expr->as.ident.name
                );
            }
            return JUST_SHAPE_UNKNOWN;
        }

        case EXPR_UNARY: {
            JustShapeId op_s = analyze_expr(a, expr->as.unary.operand);
            (void)op_s;
            if (expr->as.unary.op == TOK_BANG) return a->res->shapes.bool_id;
            if (expr->as.unary.op == TOK_MINUS || expr->as.unary.op == TOK_TILDE || expr->as.unary.op == TOK_HASH) {
                return a->res->shapes.number_id;
            }
            return JUST_SHAPE_UNKNOWN;
        }

        case EXPR_BINARY: {
            JustShapeId ls = analyze_expr(a, expr->as.binary.left);
            JustShapeId rs = analyze_expr(a, expr->as.binary.right);
            switch (expr->as.binary.op) {
                case TOK_DOT_DOT:
                    return a->res->shapes.string_id;
                case TOK_EQUAL_EQUAL:
                case TOK_BANG_EQUAL:
                case TOK_LESS:
                case TOK_LESS_EQUAL:
                case TOK_GREATER:
                case TOK_GREATER_EQUAL:
                    return a->res->shapes.bool_id;
                case TOK_PLUS:
                case TOK_MINUS:
                case TOK_STAR:
                case TOK_SLASH:
                case TOK_PERCENT:
                    // If operand is a table with metatable (e.g. Vec2 + Vec2), preserve its shape!
                    if (ls != JUST_SHAPE_UNKNOWN && ls < a->res->shapes.count &&
                        a->res->shapes.items[ls].kind == SHAPE_TABLE) {
                        return ls;
                    }
                    if (rs != JUST_SHAPE_UNKNOWN && rs < a->res->shapes.count &&
                        a->res->shapes.items[rs].kind == SHAPE_TABLE) {
                        return rs;
                    }
                    return a->res->shapes.number_id;
                default:
                    return a->res->shapes.number_id;
            }
        }

        case EXPR_LOGICAL: {
            JustShapeId ls = analyze_expr(a, expr->as.logical.left);
            JustShapeId rs = analyze_expr(a, expr->as.logical.right);
            if (expr->as.logical.op == TOK_QUESTION_QUESTION) {
                return just_shape_union(&a->res->shapes, just_shape_remove_nil(&a->res->shapes, ls), rs);
            }
            return just_shape_union(&a->res->shapes, ls, rs);
        }

        case EXPR_TERNARY: {
            (void)analyze_expr(a, expr->as.ternary.condition);
            JustShapeId ts = analyze_expr(a, expr->as.ternary.then_branch);
            JustShapeId es = analyze_expr(a, expr->as.ternary.else_branch);
            return just_shape_union(&a->res->shapes, ts, es);
        }

        case EXPR_ASSIGN: {
            JustShapeId vs = analyze_expr(a, expr->as.assign.value);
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
                } else if (vs != JUST_SHAPE_UNKNOWN) {
                    sym->shape = just_shape_union(&a->res->shapes, sym->shape, vs);
                }
            }
            return vs;
        }

        case EXPR_CALL: {
            JustShapeId callee_shape = analyze_expr(a, expr->as.call.callee);
            JustShapeId arg_shapes[16];
            size_t arg_n = expr->as.call.arg_count;
            for (size_t i = 0; i < arg_n; i++) {
                JustShapeId as = analyze_expr(a, expr->as.call.args[i].value);
                if (i < 16) arg_shapes[i] = as;
            }

            if (expr->as.call.is_method) {
                char mname[128];
                size_t ml = expr->as.call.method_name.length < 127 ? expr->as.call.method_name.length : 127;
                memcpy(mname, expr->as.call.method_name.name, ml);
                mname[ml] = '\0';
                JustShapeId mshape = just_shape_lookup_member(
                    &a->res->shapes, callee_shape, mname, nullptr, nullptr, 0
                );
                if (mshape != JUST_SHAPE_UNKNOWN && mshape < a->res->shapes.count &&
                    a->res->shapes.items[mshape].kind == SHAPE_FUNCTION) {
                    return a->res->shapes.items[mshape].as.func.return_shape;
                }
                return JUST_SHAPE_UNKNOWN;
            }

            // Built-in special calls: require("..."), setmetatable(t, mt), tostring/tonumber/type/typeof
            if (expr->as.call.callee != nullptr && expr->as.call.callee->kind == EXPR_IDENT) {
                const JustIdent* cid = &expr->as.call.callee->as.ident;
                if (cid->length == 7 && memcmp(cid->name, "require", 7) == 0 &&
                    arg_n >= 1 && expr->as.call.args[0].value != nullptr &&
                    expr->as.call.args[0].value->kind == EXPR_STRING) {
                    return resolve_require_shape(
                        a,
                        expr->as.call.args[0].value->as.string.chars,
                        expr->as.call.args[0].value->as.string.length,
                        expr->line
                    );
                }
                if (cid->length == 12 && memcmp(cid->name, "setmetatable", 12) == 0 && arg_n >= 2) {
                    if (arg_shapes[0] != JUST_SHAPE_UNKNOWN && arg_shapes[1] != JUST_SHAPE_UNKNOWN) {
                        just_shape_table_set_metatable(&a->res->shapes, arg_shapes[0], arg_shapes[1]);
                    }
                    return arg_shapes[0];
                }
                if ((cid->length == 8 && memcmp(cid->name, "tostring", 8) == 0) ||
                    (cid->length == 4 && memcmp(cid->name, "type", 4) == 0) ||
                    (cid->length == 6 && memcmp(cid->name, "typeof", 6) == 0)) {
                    return a->res->shapes.string_id;
                }
                if (cid->length == 8 && memcmp(cid->name, "tonumber", 8) == 0) {
                    return a->res->shapes.number_id;
                }
            }

            // Interprocedural return-shape & call-site instantiation!
            if (callee_shape != JUST_SHAPE_UNKNOWN && callee_shape < a->res->shapes.count &&
                a->res->shapes.items[callee_shape].kind == SHAPE_FUNCTION) {
                int pri = a->res->shapes.items[callee_shape].as.func.param_return_index;
                if (pri >= 0 && (size_t)pri < arg_n && (size_t)pri < 16) {
                    return arg_shapes[pri];
                }
                return a->res->shapes.items[callee_shape].as.func.return_shape;
            }
            return JUST_SHAPE_UNKNOWN;
        }

        case EXPR_FUNCTION:
            return analyze_function_body(
                a,
                expr->as.function.params,
                expr->as.function.param_count,
                expr->as.function.is_variadic,
                expr->as.function.body,
                JUST_SHAPE_UNKNOWN
            );

        case EXPR_MATCH: {
            (void)analyze_expr(a, expr->as.match_expr.subject);
            JustShapeId res_s = JUST_SHAPE_UNKNOWN;
            for (size_t i = 0; i < expr->as.match_expr.arm_count; i++) {
                const JustMatchArm* arm = &expr->as.match_expr.arms[i];
                for (size_t p = 0; p < arm->pattern_count; p++) {
                    (void)analyze_expr(a, arm->patterns[p]);
                }
                if (arm->body_expr != nullptr) {
                    JustShapeId bs = analyze_expr(a, arm->body_expr);
                    res_s = just_shape_union(&a->res->shapes, res_s, bs);
                }
                if (arm->body_block != nullptr) {
                    analyze_stmt(a, arm->body_block);
                }
            }
            return res_s;
        }

        case EXPR_TABLE_LITERAL: {
            JustShapeId tbl = just_shape_new_table(&a->res->shapes, false);
            for (size_t i = 0; i < expr->as.table_lit.field_count; i++) {
                const JustTableField* f = &expr->as.table_lit.fields[i];
                JustShapeId ks = analyze_expr(a, f->key);
                JustShapeId vs = analyze_expr(a, f->value);
                (void)ks;
                if (f->is_spread) {
                    if (expr->as.table_lit.is_array) {
                        just_shape_table_merge_elem(&a->res->shapes, tbl, just_shape_array_elem(&a->res->shapes, vs));
                    }
                } else if (expr->as.table_lit.is_array || f->key == nullptr) {
                    just_shape_table_merge_elem(&a->res->shapes, tbl, vs);
                } else if (f->key->kind == EXPR_STRING) {
                    just_shape_table_set_field(
                        &a->res->shapes,
                        tbl,
                        f->key->as.string.chars,
                        f->key->as.string.length,
                        vs,
                        false,
                        a->file_path,
                        f->key->line
                    );
                    if (f->key->as.string.length == 6 &&
                        memcmp(f->key->as.string.chars, "__type", 6) == 0 &&
                        f->value != nullptr && f->value->kind == EXPR_STRING) {
                        just_shape_table_set_type_name(
                            &a->res->shapes, tbl, f->value->as.string.chars, f->value->as.string.length
                        );
                    }
                }
            }
            return tbl;
        }

        case EXPR_INDEX: {
            JustShapeId obj_s = analyze_expr(a, expr->as.index_expr.object);
            (void)analyze_expr(a, expr->as.index_expr.key);
            if (expr->as.index_expr.key != nullptr && expr->as.index_expr.key->kind == EXPR_STRING) {
                char kbuf[128];
                size_t kl = expr->as.index_expr.key->as.string.length < 127
                    ? expr->as.index_expr.key->as.string.length
                    : 127;
                memcpy(kbuf, expr->as.index_expr.key->as.string.chars, kl);
                kbuf[kl] = '\0';
                JustShapeId m = just_shape_lookup_member(&a->res->shapes, obj_s, kbuf, nullptr, nullptr, 0);
                if (expr->as.index_expr.is_optional && m != JUST_SHAPE_UNKNOWN) {
                    return just_shape_union(&a->res->shapes, m, a->res->shapes.nil_id);
                }
                return m;
            }
            return just_shape_array_elem(&a->res->shapes, obj_s);
        }

        case EXPR_SET_INDEX: {
            JustShapeId obj_s = analyze_expr(a, expr->as.set_index.object);
            (void)analyze_expr(a, expr->as.set_index.key);
            JustShapeId val_s = analyze_expr(a, expr->as.set_index.value);

            if (expr->as.set_index.object != nullptr &&
                expr->as.set_index.object->kind == EXPR_IDENT) {
                size_t idx = analyzer_resolve(
                    a,
                    expr->as.set_index.object->as.ident.name,
                    expr->as.set_index.object->as.ident.length
                );
                if (idx != SIZE_MAX && a->res->symbols[idx].is_readonly_table) {
                    add_diag(
                        a->res,
                        JUST_DIAG_ERROR,
                        expr->line,
                        "Cannot mutate readonly table '%s'.",
                        a->res->symbols[idx].name
                    );
                    return val_s;
                }
            }
            if (obj_s != JUST_SHAPE_UNKNOWN && obj_s < a->res->shapes.count &&
                a->res->shapes.items[obj_s].kind == SHAPE_TABLE) {
                if (expr->as.set_index.key != nullptr && expr->as.set_index.key->kind == EXPR_STRING) {
                    just_shape_table_set_field(
                        &a->res->shapes,
                        obj_s,
                        expr->as.set_index.key->as.string.chars,
                        expr->as.set_index.key->as.string.length,
                        val_s,
                        false,
                        a->file_path,
                        expr->line
                    );
                    if (expr->as.set_index.key->as.string.length == 6 &&
                        memcmp(expr->as.set_index.key->as.string.chars, "__type", 6) == 0 &&
                        expr->as.set_index.value != nullptr &&
                        expr->as.set_index.value->kind == EXPR_STRING) {
                        just_shape_table_set_type_name(
                            &a->res->shapes,
                            obj_s,
                            expr->as.set_index.value->as.string.chars,
                            expr->as.set_index.value->as.string.length
                        );
                    }
                } else {
                    just_shape_table_merge_elem(&a->res->shapes, obj_s, val_s);
                }
            }
            return val_s;
        }
    }
    return JUST_SHAPE_UNKNOWN;
}

static void analyze_stmt(Analyzer* a, const JustStmt* stmt) {
    if (stmt == nullptr) return;
    switch (stmt->kind) {
        case STMT_EXPR:
            (void)analyze_expr(a, stmt->as.expr);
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
            JustShapeId val_shapes[32];
            size_t vc = stmt->as.var_decl.value_count;
            for (size_t i = 0; i < vc; i++) {
                JustShapeId vs = analyze_expr(a, stmt->as.var_decl.values[i]);
                if (i < 32) val_shapes[i] = vs;
            }
            for (size_t i = 0; i < stmt->as.var_decl.name_count; i++) {
                const JustIdent* id = &stmt->as.var_decl.names[i];
                bool is_blank = (id->length == 1 && id->name[0] == '_');
                JustShapeId vshape = (i < vc && i < 32) ? val_shapes[i] : JUST_SHAPE_UNKNOWN;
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
                    (void)analyzer_add_symbol(a, id->name, id->length, JUST_SYM_VARIABLE, mods, id->line, vshape);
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
                        } else if (vshape != JUST_SHAPE_UNKNOWN) {
                            sym->shape = just_shape_union(&a->res->shapes, sym->shape, vshape);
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
            size_t sym_idx = analyzer_find_in_current_scope(a, id->name, id->length);
            if (sym_idx != SIZE_MAX) {
                if (a->res->symbols[sym_idx].line != id->line &&
                    (a->res->symbols[sym_idx].modifiers & JUST_MOD_CONST) != 0) {
                    add_diag(
                        a->res,
                        JUST_DIAG_ERROR,
                        id->line,
                        "Cannot overload or reassign const function '%s'.",
                        a->res->symbols[sym_idx].name
                    );
                }
            } else {
                sym_idx = analyzer_add_symbol(
                    a, id->name, id->length, JUST_SYM_FUNCTION, mods, id->line, JUST_SHAPE_UNKNOWN
                );
            }
            JustShapeId fn_shape = analyze_function_body(
                a,
                stmt->as.function_decl.params,
                stmt->as.function_decl.param_count,
                stmt->as.function_decl.is_variadic,
                stmt->as.function_decl.body,
                JUST_SHAPE_UNKNOWN
            );
            if (sym_idx != SIZE_MAX) {
                a->res->symbols[sym_idx].shape = fn_shape;
            }
            break;
        }
        case STMT_METHOD_DECL: {
            JustShapeId target_shape = analyze_expr(a, stmt->as.method_decl.target);
            (void)analyze_expr(a, stmt->as.method_decl.key);
            const JustExpr* fn = stmt->as.method_decl.fn_expr;
            bool is_method = false;
            JustShapeId fn_shape = JUST_SHAPE_UNKNOWN;
            if (fn != nullptr && fn->kind == EXPR_FUNCTION) {
                if (fn->as.function.param_count > 0 &&
                    fn->as.function.params[0].name.length == 4 &&
                    memcmp(fn->as.function.params[0].name.name, "self", 4) == 0) {
                    is_method = true;
                }
                fn_shape = analyze_function_body(
                    a,
                    fn->as.function.params,
                    fn->as.function.param_count,
                    fn->as.function.is_variadic,
                    fn->as.function.body,
                    is_method ? target_shape : JUST_SHAPE_UNKNOWN
                );
            }
            if (target_shape != JUST_SHAPE_UNKNOWN &&
                stmt->as.method_decl.key != nullptr &&
                stmt->as.method_decl.key->kind == EXPR_STRING) {
                just_shape_table_set_field(
                    &a->res->shapes,
                    target_shape,
                    stmt->as.method_decl.key->as.string.chars,
                    stmt->as.method_decl.key->as.string.length,
                    fn_shape,
                    is_method,
                    a->file_path,
                    stmt->line
                );
            }
            break;
        }
        case STMT_ENUM: {
            uint8_t mods = stmt->as.enum_decl.modifiers;
            if ((mods & JUST_MOD_PUBLIC) && a->scope_depth > 0) {
                add_diag(a->res, JUST_DIAG_ERROR, stmt->line, "'public' is only allowed at module top-level.");
            }
            const JustIdent* id = &stmt->as.enum_decl.name;
            JustShapeId etbl = just_shape_new_table(&a->res->shapes, true);
            just_shape_table_set_type_name(&a->res->shapes, etbl, "Enum", 4);
            (void)analyzer_add_symbol(
                a, id->name, id->length, JUST_SYM_ENUM,
                (uint8_t)(mods | JUST_MOD_CONST | JUST_MOD_READONLY), id->line, etbl
            );
            analyzer_begin_scope(a);
            for (size_t i = 0; i < stmt->as.enum_decl.member_count; i++) {
                const JustEnumMember* m = &stmt->as.enum_decl.members[i];
                JustShapeId ms = m->value != nullptr ? analyze_expr(a, m->value) : a->res->shapes.number_id;
                just_shape_table_set_field(
                    &a->res->shapes, etbl, m->name.name, m->name.length, ms, false, a->file_path, m->name.line
                );
                (void)analyzer_add_symbol(
                    a, m->name.name, m->name.length, JUST_SYM_PARAM, JUST_MOD_CONST, m->name.line, ms
                );
            }
            analyzer_end_scope(a);
            break;
        }
        case STMT_IF: {
            (void)analyze_expr(a, stmt->as.if_stmt.condition);
            // CFG Narrowing: `if (x != nil)` removes `nil` from x's shape inside then_branch!
            size_t narrowed_idx = SIZE_MAX;
            JustShapeId saved_shape = JUST_SHAPE_UNKNOWN;
            const JustExpr* cond = stmt->as.if_stmt.condition;
            if (cond != nullptr && cond->kind == EXPR_BINARY && cond->as.binary.op == TOK_BANG_EQUAL) {
                const JustExpr* id_expr = nullptr;
                if (cond->as.binary.left->kind == EXPR_IDENT && cond->as.binary.right->kind == EXPR_NIL) {
                    id_expr = cond->as.binary.left;
                } else if (cond->as.binary.right->kind == EXPR_IDENT && cond->as.binary.left->kind == EXPR_NIL) {
                    id_expr = cond->as.binary.right;
                }
                if (id_expr != nullptr) {
                    narrowed_idx = analyzer_resolve(a, id_expr->as.ident.name, id_expr->as.ident.length);
                    if (narrowed_idx != SIZE_MAX) {
                        saved_shape = a->res->symbols[narrowed_idx].shape;
                        a->res->symbols[narrowed_idx].shape = just_shape_remove_nil(&a->res->shapes, saved_shape);
                    }
                }
            }
            analyze_stmt(a, stmt->as.if_stmt.then_branch);
            if (narrowed_idx != SIZE_MAX) {
                a->res->symbols[narrowed_idx].shape = saved_shape;
            }
            analyze_stmt(a, stmt->as.if_stmt.else_branch);
            break;
        }
        case STMT_WHILE:
            (void)analyze_expr(a, stmt->as.while_stmt.condition);
            a->loop_depth++;
            analyze_stmt(a, stmt->as.while_stmt.body);
            a->loop_depth--;
            break;
        case STMT_DO_WHILE:
            a->loop_depth++;
            analyze_stmt(a, stmt->as.do_while_stmt.body);
            a->loop_depth--;
            (void)analyze_expr(a, stmt->as.do_while_stmt.condition);
            break;
        case STMT_FOR:
            (void)analyze_expr(a, stmt->as.for_stmt.start);
            (void)analyze_expr(a, stmt->as.for_stmt.limit);
            (void)analyze_expr(a, stmt->as.for_stmt.step);
            analyzer_begin_scope(a);
            (void)analyzer_add_symbol(
                a,
                stmt->as.for_stmt.var.name,
                stmt->as.for_stmt.var.length,
                JUST_SYM_PARAM,
                JUST_MOD_NONE,
                stmt->as.for_stmt.var.line,
                a->res->shapes.number_id
            );
            a->loop_depth++;
            analyze_stmt(a, stmt->as.for_stmt.body);
            a->loop_depth--;
            analyzer_end_scope(a);
            break;
        case STMT_FOR_IN: {
            JustShapeId iter_s = analyze_expr(a, stmt->as.for_in_stmt.iterator);
            JustShapeId elem_s = JUST_SHAPE_UNKNOWN;
            JustShapeId key_s = JUST_SHAPE_UNKNOWN;
            // Infer element shape for `for _, v in ipairs(arr)` / `for k, v in pairs(tbl)` / `for k, v in tbl`
            const JustExpr* it = stmt->as.for_in_stmt.iterator;
            if (it != nullptr && it->kind == EXPR_CALL && it->as.call.callee != nullptr &&
                it->as.call.callee->kind == EXPR_IDENT && it->as.call.arg_count >= 1) {
                const JustIdent* fn = &it->as.call.callee->as.ident;
                if ((fn->length == 6 && memcmp(fn->name, "ipairs", 6) == 0) ||
                    (fn->length == 5 && memcmp(fn->name, "pairs", 5) == 0)) {
                    JustShapeId tbl_s = analyze_expr(a, it->as.call.args[0].value);
                    elem_s = just_shape_array_elem(&a->res->shapes, tbl_s);
                    if (fn->length == 6) key_s = a->res->shapes.number_id;
                }
            } else {
                elem_s = just_shape_array_elem(&a->res->shapes, iter_s);
            }
            analyzer_begin_scope(a);
            for (size_t i = 0; i < stmt->as.for_in_stmt.var_count; i++) {
                JustShapeId vs = (i == 0) ? key_s : (i == 1 ? elem_s : JUST_SHAPE_UNKNOWN);
                (void)analyzer_add_symbol(
                    a,
                    stmt->as.for_in_stmt.vars[i].name,
                    stmt->as.for_in_stmt.vars[i].length,
                    JUST_SYM_PARAM,
                    JUST_MOD_NONE,
                    stmt->as.for_in_stmt.vars[i].line,
                    vs
                );
            }
            a->loop_depth++;
            analyze_stmt(a, stmt->as.for_in_stmt.body);
            a->loop_depth--;
            analyzer_end_scope(a);
            break;
        }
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
        case STMT_RETURN: {
            JustShapeId first_ret = JUST_SHAPE_UNKNOWN;
            for (size_t i = 0; i < stmt->as.return_stmt.value_count; i++) {
                JustShapeId rs = analyze_expr(a, stmt->as.return_stmt.values[i]);
                if (i == 0) first_ret = rs;
            }
            if (a->fn_frame != nullptr) {
                if (first_ret != JUST_SHAPE_UNKNOWN) {
                    a->fn_frame->return_shape = just_shape_union(
                        &a->res->shapes, a->fn_frame->return_shape, first_ret
                    );
                }
                // Detect `return param_i` for call-site instantiation!
                if (stmt->as.return_stmt.value_count == 1 &&
                    stmt->as.return_stmt.values[0] != nullptr &&
                    stmt->as.return_stmt.values[0]->kind == EXPR_IDENT) {
                    const JustIdent* rid = &stmt->as.return_stmt.values[0]->as.ident;
                    size_t ridx = analyzer_resolve(a, rid->name, rid->length);
                    if (ridx != SIZE_MAX) {
                        for (size_t p = 0; p < a->fn_frame->param_count; p++) {
                            if (a->fn_frame->param_start_active + p < a->active_count &&
                                a->active[a->fn_frame->param_start_active + p] == ridx) {
                                a->fn_frame->param_return_index = (int)p;
                                break;
                            }
                        }
                    }
                }
            } else if (first_ret != JUST_SHAPE_UNKNOWN) {
                a->explicit_return_shape = first_ret;
            }
            break;
        }
    }
}

static void analyze_source_impl(
    const char* source,
    const char* file_path,
    const char* project_root,
    int import_depth,
    JustAnalysisResult* out_result
) {
    just_analysis_init(out_result);
    if (source == nullptr) return;

    JustArena arena;
    just_arena_init(&arena, 8192);
    JustProgram program = {0};
    JustParseResult pres = just_parse_tolerant(source, &arena, &program);

    if (pres.had_error) {
        add_diag(out_result, JUST_DIAG_ERROR, pres.error_line, "%s", pres.error_message);
    }

    Analyzer a = {
        .res = out_result,
        .file_path = file_path,
        .project_root = project_root,
        .scope_depth = 0,
        .loop_depth = 0,
        .import_depth = import_depth,
        .fn_frame = nullptr,
        .explicit_return_shape = JUST_SHAPE_UNKNOWN,
    };

    // Pre-pass: register top-level functions so mutual recursion works cleanly.
    for (const JustStmt* s = program.head; s != nullptr; s = s->next) {
        if (s->kind == STMT_FUNCTION) {
            const JustIdent* id = &s->as.function_decl.name;
            if (analyzer_find_in_current_scope(&a, id->name, id->length) == SIZE_MAX) {
                (void)analyzer_add_symbol(
                    &a, id->name, id->length, JUST_SYM_FUNCTION,
                    s->as.function_decl.modifiers, id->line, JUST_SHAPE_UNKNOWN
                );
            }
        }
    }

    for (const JustStmt* s = program.head; s != nullptr; s = s->next) {
        analyze_stmt(&a, s);
    }

    // Build module export shape (public symbols, or explicit top-level return).
    JustShapeId exp_tbl = just_shape_new_table(&out_result->shapes, true);
    bool has_public = false;
    for (size_t i = 0; i < out_result->symbol_count; i++) {
        const JustAnalyzedSymbol* sym = &out_result->symbols[i];
        if (sym->scope_depth == 0 && (sym->modifiers & JUST_MOD_PUBLIC) != 0 && sym->name != nullptr) {
            has_public = true;
            just_shape_table_set_field(
                &out_result->shapes,
                exp_tbl,
                sym->name,
                strlen(sym->name),
                sym->shape,
                false,
                file_path,
                sym->line
            );
        }
    }
    if (has_public) {
        out_result->exports_shape = exp_tbl;
    } else if (a.explicit_return_shape != JUST_SHAPE_UNKNOWN) {
        out_result->exports_shape = a.explicit_return_shape;
    } else {
        out_result->exports_shape = exp_tbl;
    }

    char exp_fmt[1024];
    just_shape_format(&out_result->shapes, out_result->exports_shape, exp_fmt, sizeof(exp_fmt), 0);
    out_result->exports_hash = fnv1a_64(exp_fmt);

    free(a.active);
    just_arena_free(&arena);
}

void just_analyze_source(
    const char* source,
    const char* file_path,
    const char* project_root,
    JustAnalysisResult* out_result
) {
    analyze_source_impl(source, file_path, project_root, 0, out_result);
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

JustShapeId just_analysis_resolve_chain(
    const JustAnalysisResult* res,
    const char* chain_text,
    const char** out_def_file,
    int* out_def_line
) {
    if (res == nullptr || chain_text == nullptr || *chain_text == '\0') {
        return JUST_SHAPE_UNKNOWN;
    }
    const char* p = chain_text;
    // Extract root identifier
    char seg[128];
    size_t len = 0;
    while (*p != '\0' && (isalnum((unsigned char)*p) || *p == '_') && len < 127) {
        seg[len++] = *p++;
    }
    seg[len] = '\0';
    if (len == 0) return JUST_SHAPE_UNKNOWN;

    const JustAnalyzedSymbol* root = just_analysis_find_symbol(res, seg);
    if (root == nullptr) return JUST_SHAPE_UNKNOWN;
    JustShapeId cur = root->shape;
    if (out_def_file != nullptr) *out_def_file = root->def_file;
    if (out_def_line != nullptr) *out_def_line = root->line;

    while (*p != '\0') {
        if (*p == '[' ) {
            // Skip `[...]` and step into array_elem
            int depth = 1;
            p++;
            while (*p != '\0' && depth > 0) {
                if (*p == '[') depth++;
                else if (*p == ']') depth--;
                p++;
            }
            cur = just_shape_array_elem(&res->shapes, cur);
        } else if (*p == '.' || *p == ':' || (*p == '?' && p[1] == '.')) {
            if (*p == '?') p++;
            p++;
            len = 0;
            while (*p != '\0' && (isalnum((unsigned char)*p) || *p == '_') && len < 127) {
                seg[len++] = *p++;
            }
            seg[len] = '\0';
            if (len == 0) break;
            cur = just_shape_lookup_member(&res->shapes, cur, seg, out_def_file, out_def_line, 0);
        } else {
            break;
        }
    }
    return cur;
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
