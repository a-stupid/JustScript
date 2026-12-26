#ifndef JUST_ANALYZER_H
#define JUST_ANALYZER_H

#include "common.h"
#include "shape.h"

typedef enum : uint8_t {
    JUST_DIAG_ERROR = 1,
    JUST_DIAG_WARNING = 2,
} JustDiagSeverity;

typedef struct {
    JustDiagSeverity severity;
    int line;
    char message[256];
} JustDiagnostic;

typedef enum : uint8_t {
    JUST_SYM_VARIABLE = 0,
    JUST_SYM_FUNCTION,
    JUST_SYM_PARAM,
    JUST_SYM_ENUM,
} JustSymbolKind;

typedef struct {
    char* name;
    JustSymbolKind kind;
    uint8_t modifiers;
    int line;
    int scope_depth;
    int ref_count;
    bool is_readonly_table;
    JustShapeId shape;
    char* def_file; // Optional: external file if imported
} JustAnalyzedSymbol;

typedef struct {
    int line;
    int column;
    bool is_colon;
    JustShapeId receiver_shape;
} JustIncompleteSite;

typedef struct {
    JustShapeArena shapes;

    JustDiagnostic* diags;
    size_t diag_count;
    size_t diag_capacity;
    size_t error_count;
    size_t warning_count;

    JustAnalyzedSymbol* symbols;
    size_t symbol_count;
    size_t symbol_capacity;

    JustIncompleteSite* incomplete_sites;
    size_t incomplete_count;
    size_t incomplete_capacity;

    JustShapeId exports_shape;
    uint64_t exports_hash;
} JustAnalysisResult;

void just_analysis_init(JustAnalysisResult* res);
void just_analysis_free(JustAnalysisResult* res);

// Analyzes JustScript source code using the tolerant parser + 5-layer shape/module engine.
void just_analyze_source(
    const char* source,
    const char* file_path,
    const char* project_root,
    JustAnalysisResult* out_result
);

// Finds the most recent symbol with `name` (for LSP hover / go-to-definition).
[[nodiscard]] const JustAnalyzedSymbol* just_analysis_find_symbol(
    const JustAnalysisResult* res,
    const char* name
);

// Resolves a dotted/indexed expression chain like "game.world.players[0].stats" to its JustShapeId,
// optionally returning the definition file and line of the final member.
[[nodiscard]] JustShapeId just_analysis_resolve_chain(
    const JustAnalysisResult* res,
    const char* chain_text,
    const char** out_def_file,
    int* out_def_line
);

// Runs `just check` on one or more file/directory paths. Returns 0 if 0 errors, 1 otherwise.
[[nodiscard]] int just_cli_check_paths(
    const char* project_root,
    int path_count,
    const char* const* paths
);

#endif // JUST_ANALYZER_H
