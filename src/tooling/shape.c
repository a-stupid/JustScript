#define _POSIX_C_SOURCE 200809L

#include "shape.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char* shape_dup_n(const char* s, size_t len) {
    char* out = (char*)malloc(len + 1);
    if (out == nullptr) return nullptr;
    if (len > 0) memcpy(out, s, len);
    out[len] = '\0';
    return out;
}

static char* shape_dup(const char* s) {
    return s != nullptr ? shape_dup_n(s, strlen(s)) : nullptr;
}

static JustShapeId alloc_shape(JustShapeArena* arena, JustShapeKind kind) {
    if (arena->count >= arena->capacity) {
        size_t new_cap = arena->capacity < 64 ? 64 : arena->capacity * 2;
        JustShape* ni = (JustShape*)realloc(arena->items, sizeof(JustShape) * new_cap);
        if (ni == nullptr) return JUST_SHAPE_UNKNOWN;
        arena->items = ni;
        arena->capacity = new_cap;
    }
    JustShapeId id = (JustShapeId)arena->count++;
    memset(&arena->items[id], 0, sizeof(JustShape));
    arena->items[id].kind = kind;
    return id;
}

static void add_std_fn(
    JustShapeArena* arena,
    JustShapeId tbl,
    const char* name,
    JustShapeId ret,
    bool is_method,
    int param_ret_idx
) {
    JustShapeId fn = just_shape_new_function(arena, nullptr, 0, true, ret, param_ret_idx);
    just_shape_table_set_field(arena, tbl, name, strlen(name), fn, is_method, nullptr, 0);
}

static void init_primitive_metatables(JustShapeArena* arena) {
    // string primitive methods (matches std/string + primitive string_mt)
    JustShapeId smt = just_shape_new_table(arena, true);
    static const char* const str_ret_str[] = {
        "upper", "lower", "trim", "sub", "replace", "repeat", "reverse", "char", "format",
    };
    for (size_t i = 0; i < sizeof(str_ret_str) / sizeof(str_ret_str[0]); i++) {
        add_std_fn(arena, smt, str_ret_str[i], arena->string_id, true, -1);
    }
    static const char* const str_ret_bool[] = { "contains", "starts_with", "ends_with" };
    for (size_t i = 0; i < sizeof(str_ret_bool) / sizeof(str_ret_bool[0]); i++) {
        add_std_fn(arena, smt, str_ret_bool[i], arena->bool_id, true, -1);
    }
    add_std_fn(arena, smt, "len", arena->number_id, true, -1);
    add_std_fn(arena, smt, "find", arena->number_id, true, -1);
    add_std_fn(arena, smt, "byte", arena->number_id, true, -1);
    JustShapeId str_arr = just_shape_new_table(arena, false);
    just_shape_table_merge_elem(arena, str_arr, arena->string_id);
    add_std_fn(arena, smt, "split", str_arr, true, -1);
    arena->string_mt_id = smt;

    // number primitive methods (matches number_mt)
    JustShapeId nmt = just_shape_new_table(arena, true);
    static const char* const num_ret_num[] = {
        "abs", "floor", "ceil", "round", "sqrt", "clamp", "sign", "sin", "cos", "tan",
    };
    for (size_t i = 0; i < sizeof(num_ret_num) / sizeof(num_ret_num[0]); i++) {
        add_std_fn(arena, nmt, num_ret_num[i], arena->number_id, true, -1);
    }
    arena->number_mt_id = nmt;
}

void just_shape_arena_init(JustShapeArena* arena) {
    memset(arena, 0, sizeof(*arena));
    (void)alloc_shape(arena, SHAPE_UNKNOWN); // id 0 = JUST_SHAPE_UNKNOWN
    arena->nil_id = alloc_shape(arena, SHAPE_NIL);
    arena->bool_id = alloc_shape(arena, SHAPE_BOOL);
    arena->number_id = alloc_shape(arena, SHAPE_NUMBER);
    arena->string_id = alloc_shape(arena, SHAPE_STRING);
    init_primitive_metatables(arena);
}

void just_shape_arena_free(JustShapeArena* arena) {
    for (size_t i = 0; i < arena->count; i++) {
        JustShape* s = &arena->items[i];
        if (s->kind == SHAPE_TABLE) {
            for (size_t f = 0; f < s->as.table.field_count; f++) {
                free(s->as.table.fields[f].name);
                free(s->as.table.fields[f].def_file);
            }
            free(s->as.table.fields);
            free(s->as.table.type_name);
        } else if (s->kind == SHAPE_FUNCTION) {
            for (size_t p = 0; p < s->as.func.param_count; p++) {
                free(s->as.func.param_names[p]);
            }
            free(s->as.func.param_names);
        }
    }
    free(arena->items);
    memset(arena, 0, sizeof(*arena));
}

JustShapeId just_shape_new_table(JustShapeArena* arena, bool is_readonly) {
    JustShapeId id = alloc_shape(arena, SHAPE_TABLE);
    if (id != JUST_SHAPE_UNKNOWN) {
        arena->items[id].as.table.is_readonly = is_readonly;
    }
    return id;
}

JustShapeId just_shape_new_function(
    JustShapeArena* arena,
    const char* const* param_names,
    size_t param_count,
    bool is_variadic,
    JustShapeId return_shape,
    int param_return_index
) {
    JustShapeId id = alloc_shape(arena, SHAPE_FUNCTION);
    if (id == JUST_SHAPE_UNKNOWN) return JUST_SHAPE_UNKNOWN;
    JustShape* s = &arena->items[id];
    s->as.func.param_count = param_count;
    s->as.func.is_variadic = is_variadic;
    s->as.func.return_shape = return_shape;
    s->as.func.param_return_index = param_return_index;
    if (param_count > 0 && param_names != nullptr) {
        s->as.func.param_names = (char**)malloc(sizeof(char*) * param_count);
        if (s->as.func.param_names != nullptr) {
            for (size_t i = 0; i < param_count; i++) {
                s->as.func.param_names[i] = shape_dup(param_names[i]);
            }
        }
    }
    return id;
}

static bool union_add_member(JustShape* u, JustShapeId m) {
    if (m == JUST_SHAPE_UNKNOWN) return false;
    for (size_t i = 0; i < u->as.uni.count; i++) {
        if (u->as.uni.members[i] == m) return false;
    }
    if (u->as.uni.count < 8) {
        u->as.uni.members[u->as.uni.count++] = m;
        return true;
    }
    return false;
}

JustShapeId just_shape_union(JustShapeArena* arena, JustShapeId a, JustShapeId b) {
    if (a == JUST_SHAPE_UNKNOWN) return b;
    if (b == JUST_SHAPE_UNKNOWN) return a;
    if (a == b) return a;

    // Flatten nested unions into a fresh union node.
    JustShapeId uid = alloc_shape(arena, SHAPE_UNION);
    if (uid == JUST_SHAPE_UNKNOWN) return a;

    JustShapeId inputs[2] = { a, b };
    for (int k = 0; k < 2; k++) {
        JustShapeId cur = inputs[k];
        if (cur < arena->count && arena->items[cur].kind == SHAPE_UNION) {
            size_t mc = arena->items[cur].as.uni.count;
            for (size_t i = 0; i < mc; i++) {
                JustShapeId sub = arena->items[cur].as.uni.members[i];
                (void)union_add_member(&arena->items[uid], sub);
            }
        } else {
            (void)union_add_member(&arena->items[uid], cur);
        }
    }
    if (arena->items[uid].as.uni.count == 1) {
        return arena->items[uid].as.uni.members[0];
    }
    return uid;
}

JustShapeId just_shape_remove_nil(JustShapeArena* arena, JustShapeId id) {
    if (id == JUST_SHAPE_UNKNOWN || id >= arena->count) return id;
    if (arena->items[id].kind == SHAPE_NIL) return JUST_SHAPE_UNKNOWN;
    if (arena->items[id].kind != SHAPE_UNION) return id;

    JustShapeId kept[8];
    size_t kcount = 0;
    size_t mc = arena->items[id].as.uni.count;
    for (size_t i = 0; i < mc; i++) {
        JustShapeId m = arena->items[id].as.uni.members[i];
        if (m < arena->count && arena->items[m].kind != SHAPE_NIL) {
            kept[kcount++] = m;
        }
    }
    if (kcount == 0) return JUST_SHAPE_UNKNOWN;
    if (kcount == 1) return kept[0];
    JustShapeId uid = alloc_shape(arena, SHAPE_UNION);
    for (size_t i = 0; i < kcount; i++) {
        (void)union_add_member(&arena->items[uid], kept[i]);
    }
    return uid;
}

void just_shape_table_set_field(
    JustShapeArena* arena,
    JustShapeId tbl_id,
    const char* name,
    size_t name_len,
    JustShapeId val_shape,
    bool is_method,
    const char* def_file,
    int def_line
) {
    if (tbl_id == JUST_SHAPE_UNKNOWN || tbl_id >= arena->count) return;
    if (arena->items[tbl_id].kind != SHAPE_TABLE || name == nullptr || name_len == 0) return;

    JustShape* t = &arena->items[tbl_id];
    for (size_t i = 0; i < t->as.table.field_count; i++) {
        JustShapeField* f = &t->as.table.fields[i];
        if (strlen(f->name) == name_len && memcmp(f->name, name, name_len) == 0) {
            if (val_shape != JUST_SHAPE_UNKNOWN) {
                f->shape = (f->shape == JUST_SHAPE_UNKNOWN)
                    ? val_shape
                    : just_shape_union(arena, f->shape, val_shape);
            }
            if (is_method) f->is_method = true;
            if (def_line > 0 && f->def_line == 0) {
                f->def_line = def_line;
                if (def_file != nullptr && f->def_file == nullptr) {
                    f->def_file = shape_dup(def_file);
                }
            }
            return;
        }
    }

    if (t->as.table.field_count >= t->as.table.field_capacity) {
        size_t new_cap = t->as.table.field_capacity < 8 ? 8 : t->as.table.field_capacity * 2;
        JustShapeField* nf = (JustShapeField*)realloc(t->as.table.fields, sizeof(JustShapeField) * new_cap);
        if (nf == nullptr) return;
        t->as.table.fields = nf;
        t->as.table.field_capacity = new_cap;
    }
    JustShapeField* f = &t->as.table.fields[t->as.table.field_count++];
    f->name = shape_dup_n(name, name_len);
    f->shape = val_shape;
    f->is_method = is_method;
    f->def_file = shape_dup(def_file);
    f->def_line = def_line;
}

void just_shape_table_merge_elem(JustShapeArena* arena, JustShapeId tbl_id, JustShapeId elem_shape) {
    if (tbl_id == JUST_SHAPE_UNKNOWN || tbl_id >= arena->count || elem_shape == JUST_SHAPE_UNKNOWN) return;
    if (arena->items[tbl_id].kind != SHAPE_TABLE) return;
    JustShapeId cur = arena->items[tbl_id].as.table.array_elem;
    JustShapeId merged = just_shape_union(arena, cur, elem_shape);
    arena->items[tbl_id].as.table.array_elem = merged;
}

void just_shape_table_set_metatable(JustShapeArena* arena, JustShapeId tbl_id, JustShapeId mt_id) {
    if (tbl_id == JUST_SHAPE_UNKNOWN || tbl_id >= arena->count) return;
    if (arena->items[tbl_id].kind != SHAPE_TABLE) return;
    arena->items[tbl_id].as.table.metatable = mt_id;
}

void just_shape_table_set_type_name(JustShapeArena* arena, JustShapeId tbl_id, const char* name, size_t len) {
    if (tbl_id == JUST_SHAPE_UNKNOWN || tbl_id >= arena->count) return;
    if (arena->items[tbl_id].kind != SHAPE_TABLE || name == nullptr || len == 0) return;
    free(arena->items[tbl_id].as.table.type_name);
    arena->items[tbl_id].as.table.type_name = shape_dup_n(name, len);
}

JustShapeId just_shape_lookup_member(
    const JustShapeArena* arena,
    JustShapeId id,
    const char* name,
    const char** out_def_file,
    int* out_def_line,
    int depth
) {
    if (depth > 8 || id == JUST_SHAPE_UNKNOWN || id >= arena->count || name == nullptr) {
        return JUST_SHAPE_UNKNOWN;
    }
    const JustShape* s = &arena->items[id];
    if (s->kind == SHAPE_STRING) {
        return just_shape_lookup_member(arena, arena->string_mt_id, name, out_def_file, out_def_line, depth + 1);
    }
    if (s->kind == SHAPE_NUMBER) {
        return just_shape_lookup_member(arena, arena->number_mt_id, name, out_def_file, out_def_line, depth + 1);
    }
    if (s->kind == SHAPE_UNION) {
        for (size_t i = 0; i < s->as.uni.count; i++) {
            JustShapeId r = just_shape_lookup_member(
                arena, s->as.uni.members[i], name, out_def_file, out_def_line, depth + 1
            );
            if (r != JUST_SHAPE_UNKNOWN) return r;
        }
        return JUST_SHAPE_UNKNOWN;
    }
    if (s->kind != SHAPE_TABLE) {
        return JUST_SHAPE_UNKNOWN;
    }

    for (size_t i = 0; i < s->as.table.field_count; i++) {
        const JustShapeField* f = &s->as.table.fields[i];
        if (strcmp(f->name, name) == 0) {
            if (out_def_file != nullptr) *out_def_file = f->def_file;
            if (out_def_line != nullptr) *out_def_line = f->def_line;
            return f->shape;
        }
    }

    // Follow metatable.__index chain (multi-level inheritance!)
    if (s->as.table.metatable != JUST_SHAPE_UNKNOWN) {
        JustShapeId idx_target = just_shape_lookup_member(
            arena, s->as.table.metatable, "__index", nullptr, nullptr, depth + 1
        );
        if (idx_target != JUST_SHAPE_UNKNOWN) {
            return just_shape_lookup_member(arena, idx_target, name, out_def_file, out_def_line, depth + 1);
        }
        // Also check direct methods on the metatable if __index wasn't explicitly set yet
        return just_shape_lookup_member(arena, s->as.table.metatable, name, out_def_file, out_def_line, depth + 1);
    }
    return JUST_SHAPE_UNKNOWN;
}

JustShapeId just_shape_array_elem(const JustShapeArena* arena, JustShapeId id) {
    if (id == JUST_SHAPE_UNKNOWN || id >= arena->count) return JUST_SHAPE_UNKNOWN;
    const JustShape* s = &arena->items[id];
    if (s->kind == SHAPE_TABLE) return s->as.table.array_elem;
    if (s->kind == SHAPE_UNION) {
        for (size_t i = 0; i < s->as.uni.count; i++) {
            JustShapeId e = just_shape_array_elem(arena, s->as.uni.members[i]);
            if (e != JUST_SHAPE_UNKNOWN) return e;
        }
    }
    return JUST_SHAPE_UNKNOWN;
}

static bool has_completion_label(const JustCompletionItem* items, size_t count, const char* label) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(items[i].label, label) == 0) return true;
    }
    return false;
}

static void collect_completions_rec(
    const JustShapeArena* arena,
    JustShapeId id,
    bool only_methods,
    JustCompletionItem* out_items,
    size_t* count,
    size_t max_items,
    int depth
) {
    if (depth > 8 || id == JUST_SHAPE_UNKNOWN || id >= arena->count || *count >= max_items) return;
    const JustShape* s = &arena->items[id];
    if (s->kind == SHAPE_STRING) {
        collect_completions_rec(arena, arena->string_mt_id, only_methods, out_items, count, max_items, depth + 1);
        return;
    }
    if (s->kind == SHAPE_NUMBER) {
        collect_completions_rec(arena, arena->number_mt_id, only_methods, out_items, count, max_items, depth + 1);
        return;
    }
    if (s->kind == SHAPE_UNION) {
        for (size_t i = 0; i < s->as.uni.count; i++) {
            collect_completions_rec(arena, s->as.uni.members[i], only_methods, out_items, count, max_items, depth + 1);
        }
        return;
    }
    if (s->kind != SHAPE_TABLE) return;

    for (size_t i = 0; i < s->as.table.field_count && *count < max_items; i++) {
        const JustShapeField* f = &s->as.table.fields[i];
        if (strncmp(f->name, "__", 2) == 0) continue; // Hide internal metamethod keys
        bool is_fn = (f->shape != JUST_SHAPE_UNKNOWN && f->shape < arena->count &&
                      arena->items[f->shape].kind == SHAPE_FUNCTION);
        if (only_methods && !f->is_method && !is_fn) continue;
        if (has_completion_label(out_items, *count, f->name)) continue;

        char detail[128];
        just_shape_format(arena, f->shape, detail, sizeof(detail), 0);
        out_items[*count].label = shape_dup(f->name);
        out_items[*count].lsp_kind = f->is_method ? 2 : (is_fn ? 3 : 5);
        out_items[*count].detail = shape_dup(detail);
        (*count)++;
    }

    if (s->as.table.metatable != JUST_SHAPE_UNKNOWN) {
        JustShapeId idx_target = just_shape_lookup_member(
            arena, s->as.table.metatable, "__index", nullptr, nullptr, depth + 1
        );
        if (idx_target != JUST_SHAPE_UNKNOWN) {
            collect_completions_rec(arena, idx_target, only_methods, out_items, count, max_items, depth + 1);
        } else {
            collect_completions_rec(arena, s->as.table.metatable, only_methods, out_items, count, max_items, depth + 1);
        }
    }
}

size_t just_shape_collect_completions(
    const JustShapeArena* arena,
    JustShapeId id,
    bool only_methods,
    JustCompletionItem* out_items,
    size_t max_items
) {
    size_t count = 0;
    collect_completions_rec(arena, id, only_methods, out_items, &count, max_items, 0);
    return count;
}

void just_completion_items_free(JustCompletionItem* items, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(items[i].label);
        free(items[i].detail);
    }
}

static void fmt_append(char* buf, size_t size, size_t* pos, const char* text) {
    if (*pos + 1 >= size) return;
    size_t avail = size - 1 - *pos;
    size_t n = strlen(text);
    if (n > avail) n = avail;
    memcpy(buf + *pos, text, n);
    *pos += n;
    buf[*pos] = '\0';
}

static void shape_format_rec(
    const JustShapeArena* arena,
    JustShapeId id,
    char* buf,
    size_t size,
    size_t* pos,
    int depth
) {
    if (id == JUST_SHAPE_UNKNOWN || id >= arena->count) {
        fmt_append(buf, size, pos, "any");
        return;
    }
    const JustShape* s = &arena->items[id];
    switch (s->kind) {
        case SHAPE_UNKNOWN: fmt_append(buf, size, pos, "any"); break;
        case SHAPE_NIL:     fmt_append(buf, size, pos, "nil"); break;
        case SHAPE_BOOL:    fmt_append(buf, size, pos, "boolean"); break;
        case SHAPE_NUMBER:  fmt_append(buf, size, pos, "number"); break;
        case SHAPE_STRING:  fmt_append(buf, size, pos, "string"); break;
        case SHAPE_FUNCTION: {
            fmt_append(buf, size, pos, "function(");
            for (size_t i = 0; i < s->as.func.param_count; i++) {
                if (i > 0) fmt_append(buf, size, pos, ", ");
                if (s->as.func.is_variadic && i + 1 == s->as.func.param_count) {
                    fmt_append(buf, size, pos, "...");
                }
                if (s->as.func.param_names != nullptr && s->as.func.param_names[i] != nullptr) {
                    fmt_append(buf, size, pos, s->as.func.param_names[i]);
                } else {
                    fmt_append(buf, size, pos, "arg");
                }
            }
            fmt_append(buf, size, pos, ")");
            if (s->as.func.return_shape != JUST_SHAPE_UNKNOWN && depth < 3) {
                fmt_append(buf, size, pos, " -> ");
                shape_format_rec(arena, s->as.func.return_shape, buf, size, pos, depth + 1);
            }
            break;
        }
        case SHAPE_UNION: {
            for (size_t i = 0; i < s->as.uni.count; i++) {
                if (i > 0) fmt_append(buf, size, pos, " | ");
                shape_format_rec(arena, s->as.uni.members[i], buf, size, pos, depth + 1);
            }
            break;
        }
        case SHAPE_TABLE: {
            const char* tname = s->as.table.type_name;
            if (tname == nullptr && s->as.table.metatable != JUST_SHAPE_UNKNOWN &&
                s->as.table.metatable < arena->count &&
                arena->items[s->as.table.metatable].kind == SHAPE_TABLE) {
                tname = arena->items[s->as.table.metatable].as.table.type_name;
            }
            if (tname != nullptr) {
                fmt_append(buf, size, pos, tname);
                if (depth >= 2 || s->as.table.field_count == 0) break;
                fmt_append(buf, size, pos, " ");
            }
            if (s->as.table.field_count == 0 && s->as.table.array_elem != JUST_SHAPE_UNKNOWN) {
                fmt_append(buf, size, pos, "[");
                if (depth < 3) {
                    shape_format_rec(arena, s->as.table.array_elem, buf, size, pos, depth + 1);
                } else {
                    fmt_append(buf, size, pos, "...");
                }
                fmt_append(buf, size, pos, "]");
                break;
            }
            if (depth >= 3) {
                fmt_append(buf, size, pos, "{ ... }");
                break;
            }
            fmt_append(buf, size, pos, "{ ");
            size_t shown = 0;
            for (size_t i = 0; i < s->as.table.field_count && shown < 6; i++) {
                const JustShapeField* f = &s->as.table.fields[i];
                if (strncmp(f->name, "__", 2) == 0) continue;
                if (shown++ > 0) fmt_append(buf, size, pos, ", ");
                fmt_append(buf, size, pos, f->name);
                fmt_append(buf, size, pos, ": ");
                shape_format_rec(arena, f->shape, buf, size, pos, depth + 1);
            }
            if (s->as.table.field_count > 6) fmt_append(buf, size, pos, ", ...");
            fmt_append(buf, size, pos, " }");
            break;
        }
    }
}

void just_shape_format(
    const JustShapeArena* arena,
    JustShapeId id,
    char* out_buf,
    size_t out_size,
    int depth
) {
    if (out_size == 0) return;
    out_buf[0] = '\0';
    size_t pos = 0;
    shape_format_rec(arena, id, out_buf, out_size, &pos, depth);
}

JustShapeId just_shape_build_std_module(JustShapeArena* arena, const char* subname) {
    if (subname == nullptr) return JUST_SHAPE_UNKNOWN;
    JustShapeId tbl = just_shape_new_table(arena, true);

    if (strcmp(subname, "math") == 0) {
        static const char* const fns[] = {
            "abs", "floor", "ceil", "round", "sqrt", "pow", "min", "max", "clamp",
            "sin", "cos", "tan", "atan2", "log", "exp", "deg", "rad", "lerp", "sign", "random",
        };
        for (size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); i++) {
            add_std_fn(arena, tbl, fns[i], arena->number_id, false, -1);
        }
        add_std_fn(arena, tbl, "randomseed", arena->nil_id, false, -1);
        just_shape_table_set_field(arena, tbl, "PI", 2, arena->number_id, false, nullptr, 0);
        just_shape_table_set_field(arena, tbl, "E", 1, arena->number_id, false, nullptr, 0);
        just_shape_table_set_field(arena, tbl, "HUGE", 4, arena->number_id, false, nullptr, 0);
        return tbl;
    }
    if (strcmp(subname, "string") == 0) {
        return arena->string_mt_id;
    }
    if (strcmp(subname, "table") == 0) {
        add_std_fn(arena, tbl, "insert", arena->nil_id, false, -1);
        add_std_fn(arena, tbl, "remove", JUST_SHAPE_UNKNOWN, false, -1);
        add_std_fn(arena, tbl, "clone", JUST_SHAPE_UNKNOWN, false, 0); // call-site preserves arg 0 shape!
        add_std_fn(arena, tbl, "freeze", JUST_SHAPE_UNKNOWN, false, 0);
        add_std_fn(arena, tbl, "isfrozen", arena->bool_id, false, -1);
        add_std_fn(arena, tbl, "keys", just_shape_new_table(arena, false), false, -1);
        add_std_fn(arena, tbl, "values", just_shape_new_table(arena, false), false, -1);
        add_std_fn(arena, tbl, "concat", arena->string_id, false, -1);
        add_std_fn(arena, tbl, "sort", arena->nil_id, false, -1);
        add_std_fn(arena, tbl, "find", arena->number_id, false, -1);
        add_std_fn(arena, tbl, "clear", arena->nil_id, false, -1);
        add_std_fn(arena, tbl, "pack", just_shape_new_table(arena, false), false, -1);
        add_std_fn(arena, tbl, "unpack", JUST_SHAPE_UNKNOWN, false, -1);
        return tbl;
    }
    if (strcmp(subname, "json") == 0) {
        add_std_fn(arena, tbl, "encode", arena->string_id, false, -1);
        add_std_fn(arena, tbl, "decode", JUST_SHAPE_UNKNOWN, false, -1);
        return tbl;
    }
    if (strcmp(subname, "io") == 0) {
        add_std_fn(arena, tbl, "read_file", arena->string_id, false, -1);
        add_std_fn(arena, tbl, "write_file", arena->bool_id, false, -1);
        add_std_fn(arena, tbl, "append_file", arena->bool_id, false, -1);
        add_std_fn(arena, tbl, "exists", arena->bool_id, false, -1);
        add_std_fn(arena, tbl, "remove", arena->bool_id, false, -1);
        add_std_fn(arena, tbl, "read_line", arena->string_id, false, -1);
        JustShapeId str_arr = just_shape_new_table(arena, false);
        just_shape_table_merge_elem(arena, str_arr, arena->string_id);
        add_std_fn(arena, tbl, "list_dir", str_arr, false, -1);
        return tbl;
    }
    if (strcmp(subname, "os") == 0) {
        add_std_fn(arena, tbl, "clock", arena->number_id, false, -1);
        add_std_fn(arena, tbl, "time", arena->number_id, false, -1);
        add_std_fn(arena, tbl, "date", arena->string_id, false, -1);
        add_std_fn(arena, tbl, "getenv", arena->string_id, false, -1);
        add_std_fn(arena, tbl, "platform", arena->string_id, false, -1);
        add_std_fn(arena, tbl, "exit", arena->nil_id, false, -1);
        JustShapeId args_arr = just_shape_new_table(arena, true);
        just_shape_table_merge_elem(arena, args_arr, arena->string_id);
        just_shape_table_set_field(arena, tbl, "args", 4, args_arr, false, nullptr, 0);
        return tbl;
    }
    if (strcmp(subname, "coroutine") == 0) {
        add_std_fn(arena, tbl, "create", JUST_SHAPE_UNKNOWN, false, -1);
        add_std_fn(arena, tbl, "resume", arena->bool_id, false, -1);
        add_std_fn(arena, tbl, "yield", JUST_SHAPE_UNKNOWN, false, -1);
        add_std_fn(arena, tbl, "status", arena->string_id, false, -1);
        add_std_fn(arena, tbl, "running", JUST_SHAPE_UNKNOWN, false, -1);
        add_std_fn(arena, tbl, "wrap", just_shape_new_function(arena, nullptr, 0, true, JUST_SHAPE_UNKNOWN, -1), false, -1);
        return tbl;
    }
    if (strcmp(subname, "task") == 0) {
        add_std_fn(arena, tbl, "spawn", JUST_SHAPE_UNKNOWN, false, -1);
        add_std_fn(arena, tbl, "defer", JUST_SHAPE_UNKNOWN, false, -1);
        add_std_fn(arena, tbl, "wait", arena->number_id, false, -1);
        add_std_fn(arena, tbl, "delay", JUST_SHAPE_UNKNOWN, false, -1);
        add_std_fn(arena, tbl, "cancel", arena->nil_id, false, -1);
        return tbl;
    }
    if (strcmp(subname, "debug") == 0) {
        add_std_fn(arena, tbl, "traceback", arena->string_id, false, -1);
        JustShapeId info_tbl = just_shape_new_table(arena, false);
        just_shape_table_set_field(arena, info_tbl, "name", 4, arena->string_id, false, nullptr, 0);
        just_shape_table_set_field(arena, info_tbl, "source", 6, arena->string_id, false, nullptr, 0);
        just_shape_table_set_field(arena, info_tbl, "line", 4, arena->number_id, false, nullptr, 0);
        just_shape_table_set_field(arena, info_tbl, "arity", 5, arena->number_id, false, nullptr, 0);
        add_std_fn(arena, tbl, "info", info_tbl, false, -1);
        add_std_fn(arena, tbl, "getmetatable", JUST_SHAPE_UNKNOWN, false, -1);
        JustShapeId mem_tbl = just_shape_new_table(arena, false);
        just_shape_table_set_field(arena, mem_tbl, "bytes_allocated", 15, arena->number_id, false, nullptr, 0);
        just_shape_table_set_field(arena, mem_tbl, "next_gc", 7, arena->number_id, false, nullptr, 0);
        just_shape_table_set_field(arena, mem_tbl, "collections", 11, arena->number_id, false, nullptr, 0);
        just_shape_table_set_field(arena, mem_tbl, "live_strings", 12, arena->number_id, false, nullptr, 0);
        add_std_fn(arena, tbl, "memory", mem_tbl, false, -1);
        return tbl;
    }
    return JUST_SHAPE_UNKNOWN;
}

JustShapeId just_shape_import(
    JustShapeArena* dst,
    const JustShapeArena* src,
    JustShapeId src_id,
    int depth
) {
    if (depth > 8 || src_id == JUST_SHAPE_UNKNOWN || src_id >= src->count) {
        return JUST_SHAPE_UNKNOWN;
    }
    const JustShape* s = &src->items[src_id];
    switch (s->kind) {
        case SHAPE_UNKNOWN: return JUST_SHAPE_UNKNOWN;
        case SHAPE_NIL:     return dst->nil_id;
        case SHAPE_BOOL:    return dst->bool_id;
        case SHAPE_NUMBER:  return dst->number_id;
        case SHAPE_STRING:  return dst->string_id;
        case SHAPE_FUNCTION: {
            JustShapeId ret = just_shape_import(dst, src, s->as.func.return_shape, depth + 1);
            return just_shape_new_function(
                dst,
                (const char* const*)s->as.func.param_names,
                s->as.func.param_count,
                s->as.func.is_variadic,
                ret,
                s->as.func.param_return_index
            );
        }
        case SHAPE_UNION: {
            JustShapeId acc = JUST_SHAPE_UNKNOWN;
            for (size_t i = 0; i < s->as.uni.count; i++) {
                JustShapeId m = just_shape_import(dst, src, s->as.uni.members[i], depth + 1);
                acc = just_shape_union(dst, acc, m);
            }
            return acc;
        }
        case SHAPE_TABLE: {
            JustShapeId nt = just_shape_new_table(dst, s->as.table.is_readonly);
            if (s->as.table.type_name != nullptr) {
                just_shape_table_set_type_name(dst, nt, s->as.table.type_name, strlen(s->as.table.type_name));
            }
            if (s->as.table.array_elem != JUST_SHAPE_UNKNOWN) {
                JustShapeId elem = just_shape_import(dst, src, s->as.table.array_elem, depth + 1);
                just_shape_table_merge_elem(dst, nt, elem);
            }
            if (s->as.table.metatable != JUST_SHAPE_UNKNOWN && s->as.table.metatable != src_id) {
                JustShapeId mt = just_shape_import(dst, src, s->as.table.metatable, depth + 1);
                just_shape_table_set_metatable(dst, nt, mt);
            }
            for (size_t i = 0; i < s->as.table.field_count; i++) {
                const JustShapeField* f = &s->as.table.fields[i];
                // Avoid infinite self-cycle when mt.__index = mt
                JustShapeId fs = (f->shape == src_id)
                    ? nt
                    : just_shape_import(dst, src, f->shape, depth + 1);
                just_shape_table_set_field(
                    dst, nt, f->name, strlen(f->name), fs, f->is_method, f->def_file, f->def_line
                );
            }
            return nt;
        }
    }
    return JUST_SHAPE_UNKNOWN;
}
