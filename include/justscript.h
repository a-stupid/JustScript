#ifndef JUSTSCRIPT_H
#define JUSTSCRIPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct JustVM JustVM;
typedef struct JustObj JustObj;

#ifndef JUST_VALUE_DEFINED
#define JUST_VALUE_DEFINED
// 64-bit NaN-boxed value representation (8 bytes).
typedef uint64_t JustValue;
#endif

// GC-pinned handle (0 = invalid / none)
typedef uint32_t JustRef;
#define JUST_REF_NONE ((JustRef)0)

// Registered host userdata type ID (0 = invalid)
typedef uint32_t JustUserdataTypeId;
#define JUST_USERDATA_TYPE_INVALID ((JustUserdataTypeId)0)

typedef enum : uint8_t {
    JUST_OK = 0,
    JUST_ERR = 1,
} JustStatus;

typedef enum : uint8_t {
    JUST_RESULT_OK = 0,
    JUST_RESULT_COMPILE_ERROR,
    JUST_RESULT_RUNTIME_ERROR,
    JUST_RESULT_OOM,
    JUST_RESULT_TIMEOUT,
    JUST_RESULT_INTERRUPTED,
} JustResultCode;

typedef struct {
    bool ok;
    JustResultCode code;
    JustValue value;
    const char* error; // Valid until next VM call or just_close()
} JustCallResult;

typedef struct JustCallContext {
    JustVM* vm;
    int arg_count;
    JustValue* args;
    JustValue result;
    bool has_error;
} JustCallContext;

typedef JustStatus (*JustHostFn)(JustCallContext* ctx);

typedef struct {
    const char* name;
    JustHostFn fn;
} JustMethodDef;

typedef struct {
    const char* name;                  // Returned by typeof(obj), e.g. "Entity"
    void (*destructor)(void* ptr);     // Called automatically during GC sweep
    const JustMethodDef* methods;      // Null-terminated array of methods
    const JustMethodDef* metamethods;  // Null-terminated array of metamethods
} JustUserdataType;

typedef struct {
    // --- Capability Sandbox (Deny-by-default with just_config_sandbox()) ---
    bool allow_io;           // Enable/disable std/io (filesystem)
    bool allow_os_env;       // Enable/disable os.getenv & os.exit (os.clock stays on)
    bool allow_require_fs;   // Enable/disable disk reads in require()
    bool readonly_builtins;  // Lock builtins & std/* (Luau safeenv-style)
    const char* project_root;

    // --- Execution Safety Limits (0 = unlimited) ---
    uint64_t max_instructions;   // Loop/call fuel budget (prevents infinite loops)
    double   timeout_seconds;    // Wall-clock deadline per invocation
    size_t   max_memory_bytes;   // Hard heap cap for this VM
    size_t   max_string_length;  // String bomb guard (`s = s .. s`, string.repeat)
    size_t   max_table_entries;  // Table bomb guard
    size_t   max_call_depth;     // Recursion depth cap (default: 256)
    size_t   max_tasks;          // Task scheduler quota (task.spawn/defer/delay)
    double   max_wait_seconds;   // Max single task.wait/delay duration

    // --- Host Callbacks ---
    void (*on_print)(void* userdata, const char* text, size_t len);
    bool (*on_require)(void* userdata, const char* specifier, char** out_source);
    void* userdata;
} JustVMConfig;

typedef struct {
    size_t bytes_allocated;
    size_t next_gc;
    size_t collections;
    size_t live_strings;
} JustGCStats;

typedef bool (*JustTableIterFn)(JustValue key, JustValue val, void* userdata);

// ---------------------------------------------------------------------------
// Lifecycle, Version & Configuration
// ---------------------------------------------------------------------------
const char*  just_version(void);
JustVMConfig just_config_default(void);
JustVMConfig just_config_sandbox(void);

JustVM* just_open(const JustVMConfig* config);
void    just_close(JustVM* vm);

// Host userdata pointer attached to the VM (from config.userdata).
void*       just_get_userdata(const JustVM* vm);
void        just_set_userdata(JustVM* vm, void* userdata);
const char* just_last_error(const JustVM* vm);
void        just_set_args(JustVM* vm, int argc, char** argv);

// Thread-safe atomic interrupt to cancel a running script from another thread.
void    just_interrupt(JustVM* vm);
void    just_clear_interrupt(JustVM* vm);

// ---------------------------------------------------------------------------
// Garbage Collector & Cooperative Task Scheduler
// ---------------------------------------------------------------------------
void           just_gc_collect(JustVM* vm);
JustGCStats    just_gc_stats(const JustVM* vm);

bool           just_scheduler_has_pending(const JustVM* vm);
JustCallResult just_scheduler_drain(JustVM* vm);

// ---------------------------------------------------------------------------
// Value Construction & Safe Accessors
// ---------------------------------------------------------------------------
JustValue just_nil(void);
JustValue just_bool(bool b);
JustValue just_num(double n);
JustValue just_str(JustVM* vm, const char* cstr);
JustValue just_str_len(JustVM* vm, const char* chars, size_t len);
JustValue just_table(JustVM* vm);
JustValue just_new_fn(JustVM* vm, const char* name, JustHostFn fn);

bool        just_is_nil(JustValue v);
bool        just_is_bool(JustValue v);
bool        just_is_num(JustValue v);
bool        just_is_str(JustValue v);
bool        just_is_table(JustValue v);
bool        just_is_func(JustValue v);
bool        just_is_thread(JustValue v);
bool        just_is_userdata(JustValue v);

bool        just_as_bool(JustValue v);
double      just_as_num(JustValue v, double fallback);
const char* just_as_str(JustValue v, const char* fallback);
const char* just_as_str_len(JustValue v, size_t* out_len);
const char* just_typeof(JustVM* vm, JustValue v);
bool        just_equals(JustValue a, JustValue b);

// ---------------------------------------------------------------------------
// Globals, Tables, Metatables, Native Modules & GC Pinning
// ---------------------------------------------------------------------------
void      just_set_global(JustVM* vm, const char* name, JustValue value);
JustValue just_get_global(JustVM* vm, const char* name);

// Registers a pre-built module table so scripts can `require("<name>")` it.
bool      just_register_module(JustVM* vm, const char* name, JustValue exports_table);

bool      just_table_set(JustVM* vm, JustValue tbl, const char* key, JustValue val);
JustValue just_table_get(JustVM* vm, JustValue tbl, const char* key);
bool      just_table_delete(JustVM* vm, JustValue tbl, const char* key);
bool      just_table_set_index(JustVM* vm, JustValue tbl, int64_t index, JustValue val);
JustValue just_table_get_index(JustVM* vm, JustValue tbl, int64_t index);
size_t    just_table_len(JustValue tbl);
size_t    just_table_count(JustValue tbl);
bool      just_table_freeze(JustValue tbl);
bool      just_table_is_frozen(JustValue tbl);
void      just_table_foreach(JustValue tbl, JustTableIterFn cb, void* userdata);

bool      just_set_metatable(JustValue tbl, JustValue mt);
JustValue just_get_metatable(JustValue tbl);

JustRef   just_ref(JustVM* vm, JustValue val);
JustValue just_ref_get(JustVM* vm, JustRef ref);
void      just_unref(JustVM* vm, JustRef ref);

// ---------------------------------------------------------------------------
// Host Functions, Compilation & Script Evaluation / Calls
// ---------------------------------------------------------------------------
JustValue   just_arg(const JustCallContext* ctx, int index);
double      just_arg_opt_num(const JustCallContext* ctx, int index, double fallback);
const char* just_arg_opt_str(const JustCallContext* ctx, int index, const char* fallback);

JustStatus  just_ok(JustCallContext* ctx, JustValue value);
JustStatus  just_fail(JustCallContext* ctx, const char* fmt, ...);

void           just_bind(JustVM* vm, const char* name, JustHostFn fn);
JustCallResult just_compile(JustVM* vm, const char* source, const char* source_name);
JustCallResult just_eval(JustVM* vm, const char* source);
JustCallResult just_eval_named(JustVM* vm, const char* source, const char* source_name);
JustCallResult just_eval_file(JustVM* vm, const char* file_path);
JustCallResult just_call(JustVM* vm, JustValue fn, int argc, const JustValue* argv);
JustCallResult just_call_method(
    JustVM* vm,
    JustValue obj,
    const char* method_name,
    int argc,
    const JustValue* argv
);

// ---------------------------------------------------------------------------
// Declarative Host Userdata
// ---------------------------------------------------------------------------
JustUserdataTypeId just_register_type(JustVM* vm, const JustUserdataType* def);
JustValue          just_new_userdata(JustVM* vm, JustUserdataTypeId type_id, void* ptr);
void*              just_as_userdata(JustValue val, JustUserdataTypeId type_id);
void*              just_check_userdata(JustCallContext* ctx, int arg_index, JustUserdataTypeId type_id);

// ---------------------------------------------------------------------------
// Embedded Static Analyzer & Shape Intelligence API (for IDEs / Game Engines)
// ---------------------------------------------------------------------------
typedef struct JustAnalysis JustAnalysis;

typedef enum : uint8_t {
    JUST_DIAG_SEVERITY_ERROR = 1,
    JUST_DIAG_SEVERITY_WARNING = 2,
} JustDiagLevel;

typedef struct {
    JustDiagLevel severity;
    int line;
    const char* message; // Valid until just_analysis_destroy()
} JustDiagInfo;

typedef struct {
    const char* file;    // File path (or NULL for in-memory buffer), valid until destroy
    int line;            // 1-based line number
} JustLocationInfo;

typedef struct {
    const char* name;    // Valid until just_analysis_destroy()
    int kind;            // 0=Variable, 1=Function, 2=Param, 3=Enum
    int line;            // 1-based declaration line
    int scope_depth;
    bool is_public;
    bool is_const;
    bool is_readonly;
} JustSymbolInfo;

typedef struct {
    char* label;         // Owned by caller; free via just_analysis_free_completions()
    int kind;            // LSP CompletionItemKind (2=Method, 3=Function, 5=Field, 6=Variable, 13=Enum)
    char* detail;        // Inferred recursive shape string
} JustCompletionInfo;

JustAnalysis* just_analyze(const char* source, const char* file_path, const char* project_root);
void          just_analysis_destroy(JustAnalysis* analysis);

size_t   just_analysis_error_count(const JustAnalysis* analysis);
size_t   just_analysis_warning_count(const JustAnalysis* analysis);
size_t   just_analysis_diag_count(const JustAnalysis* analysis);
bool     just_analysis_get_diag(const JustAnalysis* analysis, size_t index, JustDiagInfo* out_diag);

size_t   just_analysis_symbol_count(const JustAnalysis* analysis);
bool     just_analysis_get_symbol(const JustAnalysis* analysis, size_t index, JustSymbolInfo* out_sym);

// Formats the inferred recursive shape for `expr_chain` (e.g. "game.world.players[0].stats").
bool     just_analysis_hover(
    const JustAnalysis* analysis,
    const char* expr_chain,
    char* out_buf,
    size_t out_size
);

// Resolves declaration location (supports cross-file require() exports).
bool     just_analysis_definition(
    const JustAnalysis* analysis,
    const char* expr_chain,
    JustLocationInfo* out_loc
);

// Collects member completions for `expr_chain` (e.g. "game.world.players[0].stats").
size_t   just_analysis_complete(
    const JustAnalysis* analysis,
    const char* expr_chain,
    bool only_methods,
    JustCompletionInfo* out_items,
    size_t max_items
);

// Collects completions at a mid-typing incomplete line (e.g. "player.stats." on line N, 1-based).
size_t   just_analysis_complete_at_line(
    const JustAnalysis* analysis,
    int line_1based,
    JustCompletionInfo* out_items,
    size_t max_items
);

void     just_analysis_free_completions(JustCompletionInfo* items, size_t count);

// Export shape fingerprint (FNV-1a) for incremental early-cutoff caching.
uint64_t just_analysis_exports_hash(const JustAnalysis* analysis);

#ifdef __cplusplus
}
#endif

#endif // JUSTSCRIPT_H
