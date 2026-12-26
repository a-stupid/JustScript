#include "justscript.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "analyzer.h"
#include "arena.h"
#include "compiler.h"
#include "parser.h"
#include "vm_internal.h"

static JustResultCode map_interpret_result(JustInterpretResult r) {
    switch (r) {
        case JUST_INTERPRET_OK:
            return JUST_RESULT_OK;
        case JUST_INTERPRET_COMPILE_ERROR:
            return JUST_RESULT_COMPILE_ERROR;
        case JUST_INTERPRET_RUNTIME_ERROR:
            return JUST_RESULT_RUNTIME_ERROR;
        case JUST_INTERPRET_OOM_ERROR:
            return JUST_RESULT_OOM;
        case JUST_INTERPRET_TIMEOUT_ERROR:
            return JUST_RESULT_TIMEOUT;
        case JUST_INTERPRET_INTERRUPTED:
            return JUST_RESULT_INTERRUPTED;
    }
    return JUST_RESULT_RUNTIME_ERROR;
}

static int host_fn_trampoline(JustVM* vm, void* raw_fn, int arg_count, JustValue* args) {
    JustHostFn fn = nullptr;
    memcpy(&fn, &raw_fn, sizeof(fn));
    JustCallContext ctx = {
        .vm = vm,
        .arg_count = arg_count,
        .args = args,
        .result = JUST_NIL(),
        .has_error = false,
    };
    JustStatus st = fn(&ctx);
    if (st != JUST_OK || ctx.has_error || vm->fatal_error != JUST_INTERPRET_OK) {
        return -1;
    }
    just_vm_push(vm, ctx.result);
    return 1;
}

static void* host_fn_to_voidp(JustHostFn fn) {
    void* p = nullptr;
    memcpy(&p, &fn, sizeof(p));
    return p;
}

// ---------------------------------------------------------------------------
// Lifecycle & Configuration
// ---------------------------------------------------------------------------
JustVMConfig just_config_default(void) {
    return (JustVMConfig){
        .allow_io = true,
        .allow_os_env = true,
        .allow_require_fs = true,
        .readonly_builtins = false,
        .project_root = ".",
        .max_instructions = 0,
        .timeout_seconds = 0.0,
        .max_memory_bytes = 0,
        .max_string_length = 0,
        .max_table_entries = 0,
        .max_call_depth = JUST_FRAMES_MAX,
        .max_tasks = 0,
        .max_wait_seconds = 0.0,
        .on_print = nullptr,
        .on_require = nullptr,
        .userdata = nullptr,
    };
}

JustVMConfig just_config_sandbox(void) {
    return (JustVMConfig){
        .allow_io = false,
        .allow_os_env = false,
        .allow_require_fs = false,
        .readonly_builtins = true,
        .project_root = ".",
        .max_instructions = 1000000,
        .timeout_seconds = 5.0,
        .max_memory_bytes = 32u * 1024u * 1024u,
        .max_string_length = 4u * 1024u * 1024u,
        .max_table_entries = 65536u,
        .max_call_depth = 128u,
        .max_tasks = 256u,
        .max_wait_seconds = 5.0,
        .on_print = nullptr,
        .on_require = nullptr,
        .userdata = nullptr,
    };
}

JustVM* just_open(const JustVMConfig* config) {
    JustVM* vm = (JustVM*)malloc(sizeof(JustVM));
    if (vm == nullptr) {
        return nullptr;
    }
    just_vm_init(vm);

    JustVMConfig cfg = config != nullptr ? *config : just_config_default();
    vm->allow_io = cfg.allow_io;
    vm->allow_os_env = cfg.allow_os_env;
    vm->allow_require_fs = cfg.allow_require_fs;
    vm->readonly_builtins = cfg.readonly_builtins;
    vm->enforce_path_jail = (config != nullptr);
    vm->on_print = cfg.on_print;
    vm->on_require = cfg.on_require;
    vm->host_userdata = cfg.userdata;

    if (cfg.project_root != nullptr) {
        just_vm_set_project_root(vm, cfg.project_root);
    }

    vm->max_instructions = cfg.max_instructions;
    vm->timeout_seconds = cfg.timeout_seconds;
    vm->heap.max_memory_bytes = cfg.max_memory_bytes;
    vm->max_string_length = cfg.max_string_length;
    vm->max_table_entries = cfg.max_table_entries;
    vm->max_call_depth = cfg.max_call_depth > 0 ? cfg.max_call_depth : JUST_FRAMES_MAX;
    vm->max_tasks = cfg.max_tasks;
    vm->max_wait_seconds = cfg.max_wait_seconds;

    if (cfg.readonly_builtins) {
        just_table_make_readonly(vm->builtins);
    }

    return vm;
}

void just_close(JustVM* vm) {
    if (vm == nullptr) {
        return;
    }
    just_vm_free(vm);
    free(vm);
}

void just_interrupt(JustVM* vm) {
    if (vm != nullptr) {
        atomic_store_explicit(&vm->interrupt_requested, true, memory_order_relaxed);
    }
}

// ---------------------------------------------------------------------------
// Value Construction & Safe Accessors
// ---------------------------------------------------------------------------
JustValue just_nil(void) {
    return JUST_NIL();
}

JustValue just_bool(bool b) {
    return JUST_BOOL(b);
}

JustValue just_num(double n) {
    return JUST_NUMBER(n);
}

JustValue just_str(JustVM* vm, const char* cstr) {
    if (vm == nullptr || cstr == nullptr) {
        return JUST_NIL();
    }
    vm->heap.gc_suppress_depth++;
    JustValue v = JUST_OBJ(just_string_from_cstr(&vm->heap, cstr));
    vm->heap.gc_suppress_depth--;
    return v;
}

JustValue just_str_len(JustVM* vm, const char* chars, size_t len) {
    if (vm == nullptr || (chars == nullptr && len > 0)) {
        return JUST_NIL();
    }
    vm->heap.gc_suppress_depth++;
    JustValue v = JUST_OBJ(just_string_copy(&vm->heap, chars != nullptr ? chars : "", len));
    vm->heap.gc_suppress_depth--;
    return v;
}

JustValue just_table(JustVM* vm) {
    if (vm == nullptr) {
        return JUST_NIL();
    }
    vm->heap.gc_suppress_depth++;
    JustValue v = JUST_OBJ(just_table_new(&vm->heap));
    vm->heap.gc_suppress_depth--;
    return v;
}

bool just_is_nil(JustValue v)      { return JUST_IS_NIL(v); }
bool just_is_bool(JustValue v)     { return JUST_IS_BOOL(v); }
bool just_is_num(JustValue v)      { return JUST_IS_NUMBER(v); }
bool just_is_str(JustValue v)      { return JUST_IS_STRING(v); }
bool just_is_table(JustValue v)    { return JUST_IS_TABLE(v); }
bool just_is_userdata(JustValue v) { return JUST_IS_USERDATA(v); }

bool just_as_bool(JustValue v) {
    return !just_value_is_falsy(v);
}

double just_as_num(JustValue v, double fallback) {
    return JUST_IS_NUMBER(v) ? JUST_AS_NUMBER(v) : fallback;
}

const char* just_as_str(JustValue v, const char* fallback) {
    return JUST_IS_STRING(v) ? JUST_AS_CSTRING(v) : fallback;
}

// ---------------------------------------------------------------------------
// Globals, Tables & GC Pinning
// ---------------------------------------------------------------------------
void just_set_global(JustVM* vm, const char* name, JustValue value) {
    if (vm == nullptr || name == nullptr) {
        return;
    }
    vm->heap.gc_suppress_depth++;
    JustObjString* key = just_string_from_cstr(&vm->heap, name);
    (void)just_table_map_set_keep_nil(&vm->heap, &vm->module_env->entries, JUST_OBJ(key), value);
    vm->heap.gc_suppress_depth--;
}

JustValue just_get_global(JustVM* vm, const char* name) {
    if (vm == nullptr || name == nullptr) {
        return JUST_NIL();
    }
    vm->heap.gc_suppress_depth++;
    JustObjString* key = just_string_from_cstr(&vm->heap, name);
    JustValue out = JUST_NIL();
    if (!just_table_rawget(vm->module_env, JUST_OBJ(key), &out)) {
        (void)just_table_rawget(vm->builtins, JUST_OBJ(key), &out);
    }
    vm->heap.gc_suppress_depth--;
    return out;
}

bool just_table_set(JustVM* vm, JustValue tbl, const char* key, JustValue val) {
    if (vm == nullptr || !JUST_IS_TABLE(tbl) || key == nullptr) {
        return false;
    }
    vm->heap.gc_suppress_depth++;
    JustObjString* k = just_string_from_cstr(&vm->heap, key);
    bool ok = just_table_rawset(&vm->heap, JUST_AS_TABLE(tbl), JUST_OBJ(k), val);
    vm->heap.gc_suppress_depth--;
    return ok;
}

JustValue just_table_get(JustVM* vm, JustValue tbl, const char* key) {
    if (vm == nullptr || !JUST_IS_TABLE(tbl) || key == nullptr) {
        return JUST_NIL();
    }
    vm->heap.gc_suppress_depth++;
    JustObjString* k = just_string_from_cstr(&vm->heap, key);
    JustValue out = JUST_NIL();
    (void)just_table_rawget(JUST_AS_TABLE(tbl), JUST_OBJ(k), &out);
    vm->heap.gc_suppress_depth--;
    return out;
}

bool just_table_set_index(JustVM* vm, JustValue tbl, int64_t index, JustValue val) {
    if (vm == nullptr || !JUST_IS_TABLE(tbl)) {
        return false;
    }
    vm->heap.gc_suppress_depth++;
    bool ok = just_table_rawset(&vm->heap, JUST_AS_TABLE(tbl), JUST_NUMBER((double)index), val);
    vm->heap.gc_suppress_depth--;
    return ok;
}

JustValue just_table_get_index(JustVM* vm, JustValue tbl, int64_t index) {
    if (vm == nullptr || !JUST_IS_TABLE(tbl)) {
        return JUST_NIL();
    }
    JustValue out = JUST_NIL();
    (void)just_table_rawget(JUST_AS_TABLE(tbl), JUST_NUMBER((double)index), &out);
    return out;
}

JustRef just_ref(JustVM* vm, JustValue val) {
    if (vm == nullptr) {
        return JUST_REF_NONE;
    }
    for (size_t i = 0; i < vm->ref_capacity; i++) {
        if (!vm->refs[i].in_use) {
            vm->refs[i].value = val;
            vm->refs[i].in_use = true;
            return (JustRef)(i + 1);
        }
    }
    size_t old_cap = vm->ref_capacity;
    size_t new_cap = old_cap < 16 ? 16 : old_cap * 2;
    JustRefSlot* grown = (JustRefSlot*)realloc(vm->refs, sizeof(JustRefSlot) * new_cap);
    if (grown == nullptr) {
        return JUST_REF_NONE;
    }
    for (size_t i = old_cap; i < new_cap; i++) {
        grown[i].value = JUST_NIL();
        grown[i].in_use = false;
    }
    vm->refs = grown;
    vm->ref_capacity = new_cap;
    vm->refs[old_cap].value = val;
    vm->refs[old_cap].in_use = true;
    return (JustRef)(old_cap + 1);
}

JustValue just_ref_get(JustVM* vm, JustRef ref) {
    if (vm == nullptr || ref == JUST_REF_NONE || (size_t)ref > vm->ref_capacity) {
        return JUST_NIL();
    }
    JustRefSlot* slot = &vm->refs[ref - 1];
    return slot->in_use ? slot->value : JUST_NIL();
}

void just_unref(JustVM* vm, JustRef ref) {
    if (vm == nullptr || ref == JUST_REF_NONE || (size_t)ref > vm->ref_capacity) {
        return;
    }
    vm->refs[ref - 1].value = JUST_NIL();
    vm->refs[ref - 1].in_use = false;
}

// ---------------------------------------------------------------------------
// Host Functions & Script Evaluation / Calls
// ---------------------------------------------------------------------------
JustValue just_arg(const JustCallContext* ctx, int index) {
    if (ctx == nullptr || index < 0 || index >= ctx->arg_count) {
        return JUST_NIL();
    }
    return ctx->args[index];
}

double just_arg_opt_num(const JustCallContext* ctx, int index, double fallback) {
    return just_as_num(just_arg(ctx, index), fallback);
}

const char* just_arg_opt_str(const JustCallContext* ctx, int index, const char* fallback) {
    return just_as_str(just_arg(ctx, index), fallback);
}

JustStatus just_ok(JustCallContext* ctx, JustValue value) {
    if (ctx != nullptr) {
        ctx->result = value;
        ctx->has_error = false;
    }
    return JUST_OK;
}

JustStatus just_fail(JustCallContext* ctx, const char* fmt, ...) {
    if (ctx == nullptr || ctx->vm == nullptr) {
        return JUST_ERR;
    }
    ctx->has_error = true;
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    just_vm_runtime_error(ctx->vm, "%s", msg);
    return JUST_ERR;
}

void just_bind(JustVM* vm, const char* name, JustHostFn fn) {
    if (vm == nullptr || name == nullptr || fn == nullptr) {
        return;
    }
    vm->heap.gc_suppress_depth++;
    JustObjString* key = just_string_from_cstr(&vm->heap, name);
    JustObjNative* nat = just_host_native_new(&vm->heap, host_fn_trampoline, host_fn_to_voidp(fn), key);
    (void)just_table_map_set_keep_nil(&vm->heap, &vm->module_env->entries, JUST_OBJ(key), JUST_OBJ(nat));
    vm->heap.gc_suppress_depth--;
}

JustCallResult just_eval_named(JustVM* vm, const char* source, const char* source_name) {
    if (vm == nullptr || source == nullptr) {
        return (JustCallResult){
            .ok = false,
            .code = JUST_RESULT_RUNTIME_ERROR,
            .value = JUST_NIL(),
            .error = "Invalid VM or null source.",
        };
    }

    vm->error_message[0] = '\0';
    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(source, &arena, &program);
    if (parse_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", parse_res.error_message);
        just_arena_free(&arena);
        return (JustCallResult){
            .ok = false,
            .code = JUST_RESULT_COMPILE_ERROR,
            .value = JUST_NIL(),
            .error = vm->error_message,
        };
    }

    JustObjFunction* script_fn = nullptr;
    JustCompileResult comp_res = just_compile_program_named(&vm->heap, &program, source_name, &script_fn);
    just_arena_free(&arena);

    if (comp_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", comp_res.error_message);
        return (JustCallResult){
            .ok = false,
            .code = JUST_RESULT_COMPILE_ERROR,
            .value = JUST_NIL(),
            .error = vm->error_message,
        };
    }

    JustValue out = JUST_NIL();
    JustInterpretResult status = just_vm_execute_function(vm, script_fn, nullptr, &out);
    if (status != JUST_INTERPRET_OK) {
        return (JustCallResult){
            .ok = false,
            .code = map_interpret_result(status),
            .value = JUST_NIL(),
            .error = vm->error_message,
        };
    }

    return (JustCallResult){
        .ok = true,
        .code = JUST_RESULT_OK,
        .value = out,
        .error = nullptr,
    };
}

JustCallResult just_eval(JustVM* vm, const char* source) {
    return just_eval_named(vm, source, "<eval>");
}

JustCallResult just_call(JustVM* vm, JustValue fn, int argc, const JustValue* argv) {
    if (vm == nullptr) {
        return (JustCallResult){
            .ok = false,
            .code = JUST_RESULT_RUNTIME_ERROR,
            .value = JUST_NIL(),
            .error = "Invalid VM.",
        };
    }
    if (argc < 0) argc = 0;
    if (argc > 255) argc = 255;

    vm->error_message[0] = '\0';
    just_vm_reset_exec_budget(vm);

    JustValue result = JUST_NIL();
    bool ok = just_vm_call_sync(vm, fn, (uint8_t)argc, argv, &result);
    if (!ok) {
        JustInterpretResult status = vm->fatal_error != JUST_INTERPRET_OK
            ? vm->fatal_error
            : JUST_INTERPRET_RUNTIME_ERROR;
        return (JustCallResult){
            .ok = false,
            .code = map_interpret_result(status),
            .value = JUST_NIL(),
            .error = vm->error_message,
        };
    }

    return (JustCallResult){
        .ok = true,
        .code = JUST_RESULT_OK,
        .value = result,
        .error = nullptr,
    };
}

JustCallResult just_call_method(
    JustVM* vm,
    JustValue obj,
    const char* method_name,
    int argc,
    const JustValue* argv
) {
    if (vm == nullptr || method_name == nullptr) {
        return (JustCallResult){
            .ok = false,
            .code = JUST_RESULT_RUNTIME_ERROR,
            .value = JUST_NIL(),
            .error = "Invalid VM or method name.",
        };
    }
    if (argc < 0) argc = 0;
    if (argc > 254) argc = 254;

    vm->error_message[0] = '\0';
    just_vm_reset_exec_budget(vm);

    vm->heap.gc_suppress_depth++;
    JustObjString* k = just_string_from_cstr(&vm->heap, method_name);
    vm->heap.gc_suppress_depth--;

    JustValue method = JUST_NIL();
    just_vm_gc_push_root(vm, obj);
    just_vm_gc_push_root(vm, JUST_OBJ(k));
    bool got = just_vm_table_get(vm, obj, JUST_OBJ(k), &method);
    just_vm_gc_pop_roots(vm, 2);
    if (!got) {
        JustInterpretResult status = vm->fatal_error != JUST_INTERPRET_OK
            ? vm->fatal_error
            : JUST_INTERPRET_RUNTIME_ERROR;
        return (JustCallResult){
            .ok = false,
            .code = map_interpret_result(status),
            .value = JUST_NIL(),
            .error = vm->error_message,
        };
    }

    JustValue full_args[255];
    full_args[0] = obj;
    for (int i = 0; i < argc; i++) {
        full_args[i + 1] = argv[i];
    }

    JustValue result = JUST_NIL();
    bool ok = just_vm_call_sync(vm, method, (uint8_t)(argc + 1), full_args, &result);
    if (!ok) {
        JustInterpretResult status = vm->fatal_error != JUST_INTERPRET_OK
            ? vm->fatal_error
            : JUST_INTERPRET_RUNTIME_ERROR;
        return (JustCallResult){
            .ok = false,
            .code = map_interpret_result(status),
            .value = JUST_NIL(),
            .error = vm->error_message,
        };
    }

    return (JustCallResult){
        .ok = true,
        .code = JUST_RESULT_OK,
        .value = result,
        .error = nullptr,
    };
}

// ---------------------------------------------------------------------------
// Declarative Host Userdata
// ---------------------------------------------------------------------------
JustUserdataTypeId just_register_type(JustVM* vm, const JustUserdataType* def) {
    if (vm == nullptr || def == nullptr || def->name == nullptr) {
        return JUST_USERDATA_TYPE_INVALID;
    }

    if (vm->userdata_type_count == vm->userdata_type_capacity) {
        size_t new_cap = vm->userdata_type_capacity < 8 ? 8 : vm->userdata_type_capacity * 2;
        JustRegisteredType* grown = (JustRegisteredType*)realloc(
            vm->userdata_types, sizeof(JustRegisteredType) * new_cap
        );
        if (grown == nullptr) {
            return JUST_USERDATA_TYPE_INVALID;
        }
        vm->userdata_types = grown;
        vm->userdata_type_capacity = new_cap;
    }

    vm->heap.gc_suppress_depth++;
    JustObjString* type_name = just_string_from_cstr(&vm->heap, def->name);
    JustObjTable* mt = just_table_new(&vm->heap);
    (void)just_table_rawset(&vm->heap, mt,
                            JUST_OBJ(just_string_from_cstr(&vm->heap, "__type")),
                            JUST_OBJ(type_name));
    (void)just_table_rawset(&vm->heap, mt,
                            JUST_OBJ(just_string_from_cstr(&vm->heap, "__metatable")),
                            JUST_OBJ(just_string_from_cstr(&vm->heap, "locked")));

    if (def->methods != nullptr) {
        JustObjTable* methods_tbl = just_table_new(&vm->heap);
        for (size_t i = 0; def->methods[i].name != nullptr && def->methods[i].fn != nullptr; i++) {
            JustObjString* mname = just_string_from_cstr(&vm->heap, def->methods[i].name);
            JustObjNative* nat = just_host_native_new(
                &vm->heap, host_fn_trampoline, host_fn_to_voidp(def->methods[i].fn), mname
            );
            (void)just_table_rawset(&vm->heap, methods_tbl, JUST_OBJ(mname), JUST_OBJ(nat));
        }
        just_table_make_readonly(methods_tbl);
        (void)just_table_rawset(&vm->heap, mt,
                                JUST_OBJ(just_string_from_cstr(&vm->heap, "__index")),
                                JUST_OBJ(methods_tbl));
    }

    if (def->metamethods != nullptr) {
        for (size_t i = 0; def->metamethods[i].name != nullptr && def->metamethods[i].fn != nullptr; i++) {
            JustObjString* mmname = just_string_from_cstr(&vm->heap, def->metamethods[i].name);
            JustObjNative* nat = just_host_native_new(
                &vm->heap, host_fn_trampoline, host_fn_to_voidp(def->metamethods[i].fn), mmname
            );
            (void)just_table_rawset(&vm->heap, mt, JUST_OBJ(mmname), JUST_OBJ(nat));
        }
    }

    just_table_make_readonly(mt);

    size_t idx = vm->userdata_type_count++;
    vm->userdata_types[idx].name = type_name;
    vm->userdata_types[idx].metatable = mt;
    vm->userdata_types[idx].destructor = def->destructor;
    vm->heap.gc_suppress_depth--;

    return (JustUserdataTypeId)(idx + 1);
}

JustValue just_new_userdata(JustVM* vm, JustUserdataTypeId type_id, void* ptr) {
    if (vm == nullptr || type_id == JUST_USERDATA_TYPE_INVALID ||
        (size_t)type_id > vm->userdata_type_count) {
        return JUST_NIL();
    }
    vm->heap.gc_suppress_depth++;
    const JustRegisteredType* rt = &vm->userdata_types[type_id - 1];
    JustObjUserdata* ud = just_userdata_new(&vm->heap, type_id, ptr, rt->destructor, rt->metatable);
    vm->heap.gc_suppress_depth--;
    return JUST_OBJ(ud);
}

void* just_as_userdata(JustValue val, JustUserdataTypeId type_id) {
    if (!JUST_IS_USERDATA(val)) {
        return nullptr;
    }
    JustObjUserdata* ud = JUST_AS_USERDATA(val);
    if (ud->type_id != type_id) {
        return nullptr;
    }
    return ud->ptr;
}

void* just_check_userdata(JustCallContext* ctx, int arg_index, JustUserdataTypeId type_id) {
    JustValue v = just_arg(ctx, arg_index);
    void* ptr = just_as_userdata(v, type_id);
    if (ptr == nullptr) {
        const char* expected = "userdata";
        if (ctx != nullptr && ctx->vm != nullptr &&
            type_id != JUST_USERDATA_TYPE_INVALID &&
            (size_t)type_id <= ctx->vm->userdata_type_count) {
            expected = ctx->vm->userdata_types[type_id - 1].name->chars;
        }
        (void)just_fail(ctx, "Expected argument %d to be %s.", arg_index + 1, expected);
        return nullptr;
    }
    return ptr;
}

// ---------------------------------------------------------------------------
// Public Embedded Static Analyzer & Shape Intelligence API
// ---------------------------------------------------------------------------
struct JustAnalysis {
    JustAnalysisResult inner;
};

JustAnalysis* just_analyze(const char* source, const char* file_path, const char* project_root) {
    if (source == nullptr) {
        return nullptr;
    }
    JustAnalysis* a = (JustAnalysis*)calloc(1, sizeof(JustAnalysis));
    if (a == nullptr) {
        return nullptr;
    }
    just_analyze_source(source, file_path, project_root, &a->inner);
    return a;
}

void just_analysis_destroy(JustAnalysis* analysis) {
    if (analysis == nullptr) {
        return;
    }
    just_analysis_free(&analysis->inner);
    free(analysis);
}

size_t just_analysis_error_count(const JustAnalysis* analysis) {
    return analysis != nullptr ? analysis->inner.error_count : 0;
}

size_t just_analysis_warning_count(const JustAnalysis* analysis) {
    return analysis != nullptr ? analysis->inner.warning_count : 0;
}

size_t just_analysis_diag_count(const JustAnalysis* analysis) {
    return analysis != nullptr ? analysis->inner.diag_count : 0;
}

bool just_analysis_get_diag(const JustAnalysis* analysis, size_t index, JustDiagInfo* out_diag) {
    if (analysis == nullptr || out_diag == nullptr || index >= analysis->inner.diag_count) {
        return false;
    }
    const JustDiagnostic* d = &analysis->inner.diags[index];
    out_diag->severity = d->severity == JUST_DIAG_WARNING
        ? JUST_DIAG_SEVERITY_WARNING
        : JUST_DIAG_SEVERITY_ERROR;
    out_diag->line = d->line;
    out_diag->message = d->message;
    return true;
}

bool just_analysis_hover(
    const JustAnalysis* analysis,
    const char* expr_chain,
    char* out_buf,
    size_t out_size
) {
    if (analysis == nullptr || expr_chain == nullptr || out_buf == nullptr || out_size == 0) {
        return false;
    }
    JustShapeId sid = just_analysis_resolve_chain(&analysis->inner, expr_chain, nullptr, nullptr);
    if (sid == JUST_SHAPE_UNKNOWN) {
        return false;
    }
    just_shape_format(&analysis->inner.shapes, sid, out_buf, out_size, 0);
    return true;
}

bool just_analysis_definition(
    const JustAnalysis* analysis,
    const char* expr_chain,
    JustLocationInfo* out_loc
) {
    if (analysis == nullptr || expr_chain == nullptr || out_loc == nullptr) {
        return false;
    }
    const char* def_file = nullptr;
    int def_line = 0;
    (void)just_analysis_resolve_chain(&analysis->inner, expr_chain, &def_file, &def_line);
    if (def_line <= 0) {
        const JustAnalyzedSymbol* sym = just_analysis_find_symbol(&analysis->inner, expr_chain);
        if (sym != nullptr) {
            def_file = sym->def_file;
            def_line = sym->line;
        }
    }
    if (def_line <= 0) {
        return false;
    }
    out_loc->file = def_file;
    out_loc->line = def_line;
    return true;
}

static size_t copy_shape_completions(
    const JustShapeArena* arena,
    JustShapeId target,
    bool only_methods,
    JustCompletionInfo* out_items,
    size_t max_items
) {
    if (target == JUST_SHAPE_UNKNOWN || out_items == nullptr || max_items == 0) {
        return 0;
    }
    size_t cap = max_items < 256 ? max_items : 256;
    JustCompletionItem tmp[256];
    size_t n = just_shape_collect_completions(arena, target, only_methods, tmp, cap);
    for (size_t i = 0; i < n; i++) {
        out_items[i].label = tmp[i].label;   // transfer ownership
        out_items[i].kind = tmp[i].lsp_kind;
        out_items[i].detail = tmp[i].detail; // transfer ownership
    }
    return n;
}

size_t just_analysis_complete(
    const JustAnalysis* analysis,
    const char* expr_chain,
    bool only_methods,
    JustCompletionInfo* out_items,
    size_t max_items
) {
    if (analysis == nullptr || expr_chain == nullptr) {
        return 0;
    }
    JustShapeId target = just_analysis_resolve_chain(&analysis->inner, expr_chain, nullptr, nullptr);
    return copy_shape_completions(&analysis->inner.shapes, target, only_methods, out_items, max_items);
}

size_t just_analysis_complete_at_line(
    const JustAnalysis* analysis,
    int line_1based,
    JustCompletionInfo* out_items,
    size_t max_items
) {
    if (analysis == nullptr || out_items == nullptr || max_items == 0) {
        return 0;
    }
    for (size_t i = 0; i < analysis->inner.incomplete_count; i++) {
        const JustIncompleteSite* site = &analysis->inner.incomplete_sites[i];
        if (site->line == line_1based && site->receiver_shape != JUST_SHAPE_UNKNOWN) {
            return copy_shape_completions(
                &analysis->inner.shapes, site->receiver_shape, site->is_colon, out_items, max_items
            );
        }
    }
    return 0;
}

void just_analysis_free_completions(JustCompletionInfo* items, size_t count) {
    if (items == nullptr) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        free(items[i].label);
        free(items[i].detail);
        items[i].label = nullptr;
        items[i].detail = nullptr;
    }
}

uint64_t just_analysis_exports_hash(const JustAnalysis* analysis) {
    return analysis != nullptr ? analysis->inner.exports_hash : 0;
}
