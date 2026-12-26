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

// ---------------------------------------------------------------------------
// Lifecycle & Configuration
// ---------------------------------------------------------------------------
JustVMConfig just_config_default(void);
JustVMConfig just_config_sandbox(void);

JustVM* just_open(const JustVMConfig* config);
void    just_close(JustVM* vm);

// Thread-safe atomic interrupt to cancel a running script from another thread.
void    just_interrupt(JustVM* vm);

// ---------------------------------------------------------------------------
// Value Construction & Safe Accessors
// ---------------------------------------------------------------------------
JustValue just_nil(void);
JustValue just_bool(bool b);
JustValue just_num(double n);
JustValue just_str(JustVM* vm, const char* cstr);
JustValue just_str_len(JustVM* vm, const char* chars, size_t len);
JustValue just_table(JustVM* vm);

bool        just_is_nil(JustValue v);
bool        just_is_bool(JustValue v);
bool        just_is_num(JustValue v);
bool        just_is_str(JustValue v);
bool        just_is_table(JustValue v);
bool        just_is_userdata(JustValue v);

bool        just_as_bool(JustValue v);
double      just_as_num(JustValue v, double fallback);
const char* just_as_str(JustValue v, const char* fallback);

// ---------------------------------------------------------------------------
// Globals, Tables & GC Pinning (No Stack Manipulation Required)
// ---------------------------------------------------------------------------
void      just_set_global(JustVM* vm, const char* name, JustValue value);
JustValue just_get_global(JustVM* vm, const char* name);

bool      just_table_set(JustVM* vm, JustValue tbl, const char* key, JustValue val);
JustValue just_table_get(JustVM* vm, JustValue tbl, const char* key);
bool      just_table_set_index(JustVM* vm, JustValue tbl, int64_t index, JustValue val);
JustValue just_table_get_index(JustVM* vm, JustValue tbl, int64_t index);

JustRef   just_ref(JustVM* vm, JustValue val);
JustValue just_ref_get(JustVM* vm, JustRef ref);
void      just_unref(JustVM* vm, JustRef ref);

// ---------------------------------------------------------------------------
// Host Functions & Script Evaluation / Calls
// ---------------------------------------------------------------------------
JustValue   just_arg(const JustCallContext* ctx, int index);
double      just_arg_opt_num(const JustCallContext* ctx, int index, double fallback);
const char* just_arg_opt_str(const JustCallContext* ctx, int index, const char* fallback);

JustStatus  just_ok(JustCallContext* ctx, JustValue value);
JustStatus  just_fail(JustCallContext* ctx, const char* fmt, ...);

void           just_bind(JustVM* vm, const char* name, JustHostFn fn);
JustCallResult just_eval(JustVM* vm, const char* source);
JustCallResult just_eval_named(JustVM* vm, const char* source, const char* source_name);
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

#ifdef __cplusplus
}
#endif

#endif // JUSTSCRIPT_H
