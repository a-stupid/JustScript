#ifndef JUST_SHAPE_H
#define JUST_SHAPE_H

#include "common.h"

typedef uint32_t JustShapeId;

#define JUST_SHAPE_UNKNOWN ((JustShapeId)0)

typedef enum : uint8_t {
    SHAPE_UNKNOWN = 0,
    SHAPE_NIL,
    SHAPE_BOOL,
    SHAPE_NUMBER,
    SHAPE_STRING,
    SHAPE_TABLE,
    SHAPE_FUNCTION,
    SHAPE_UNION,
} JustShapeKind;

typedef struct {
    char* name;
    JustShapeId shape;
    bool is_method;
    char* def_file; // Optional: file where this field/export was defined
    int def_line;
} JustShapeField;

typedef struct {
    JustShapeKind kind;
    union {
        struct {
            JustShapeField* fields;
            size_t field_count;
            size_t field_capacity;
            JustShapeId array_elem;
            JustShapeId metatable;
            char* type_name;
            bool is_readonly;
        } table;
        struct {
            char** param_names;
            size_t param_count;
            bool is_variadic;
            JustShapeId return_shape;
            int param_return_index; // >= 0 if function returns param[i] directly (call-site instantiation)
        } func;
        struct {
            JustShapeId members[8];
            size_t count;
        } uni;
    } as;
} JustShape;

typedef struct {
    char* label;
    int lsp_kind; // 2=Method, 3=Function, 5=Field, 6=Variable, 13=Enum
    char* detail;
} JustCompletionItem;

typedef struct {
    JustShape* items;
    size_t count;
    size_t capacity;
    JustShapeId nil_id;
    JustShapeId bool_id;
    JustShapeId number_id;
    JustShapeId string_id;
    JustShapeId string_mt_id;
    JustShapeId number_mt_id;
} JustShapeArena;

void just_shape_arena_init(JustShapeArena* arena);
void just_shape_arena_free(JustShapeArena* arena);

[[nodiscard]] JustShapeId just_shape_new_table(JustShapeArena* arena, bool is_readonly);
[[nodiscard]] JustShapeId just_shape_new_function(
    JustShapeArena* arena,
    const char* const* param_names,
    size_t param_count,
    bool is_variadic,
    JustShapeId return_shape,
    int param_return_index
);
[[nodiscard]] JustShapeId just_shape_union(JustShapeArena* arena, JustShapeId a, JustShapeId b);
[[nodiscard]] JustShapeId just_shape_remove_nil(JustShapeArena* arena, JustShapeId id);

void just_shape_table_set_field(
    JustShapeArena* arena,
    JustShapeId tbl_id,
    const char* name,
    size_t name_len,
    JustShapeId val_shape,
    bool is_method,
    const char* def_file,
    int def_line
);
void just_shape_table_merge_elem(JustShapeArena* arena, JustShapeId tbl_id, JustShapeId elem_shape);
void just_shape_table_set_metatable(JustShapeArena* arena, JustShapeId tbl_id, JustShapeId mt_id);
void just_shape_table_set_type_name(JustShapeArena* arena, JustShapeId tbl_id, const char* name, size_t len);

// Recursive member lookup: checks table fields, multi-level __index chains, and primitive metatables.
[[nodiscard]] JustShapeId just_shape_lookup_member(
    const JustShapeArena* arena,
    JustShapeId id,
    const char* name,
    const char** out_def_file,
    int* out_def_line,
    int depth
);

// Returns array element shape if `id` is a table (or union containing a table).
[[nodiscard]] JustShapeId just_shape_array_elem(const JustShapeArena* arena, JustShapeId id);

// Collects completions for `.` (only_methods=false) or `:` (only_methods=true).
size_t just_shape_collect_completions(
    const JustShapeArena* arena,
    JustShapeId id,
    bool only_methods,
    JustCompletionItem* out_items,
    size_t max_items
);
void just_completion_items_free(JustCompletionItem* items, size_t count);

// Formats a human-readable recursive shape description (for LSP hover & export hashing).
void just_shape_format(
    const JustShapeArena* arena,
    JustShapeId id,
    char* out_buf,
    size_t out_size,
    int depth
);

// Builds built-in std/* module shapes (`math`, `string`, `table`, `io`, `os`, `json`, `coroutine`, `task`, `debug`).
[[nodiscard]] JustShapeId just_shape_build_std_module(JustShapeArena* arena, const char* subname);

// Clones a shape subgraph from `src` arena into `dst` arena (for cross-file module imports).
[[nodiscard]] JustShapeId just_shape_import(
    JustShapeArena* dst,
    const JustShapeArena* src,
    JustShapeId src_id,
    int depth
);

#endif // JUST_SHAPE_H
