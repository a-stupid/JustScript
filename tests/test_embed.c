#define _POSIX_C_SOURCE 200809L

#include "justscript.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// ---------------------------------------------------------------------------
// 1. Value / Handle API, just_bind, just_call, just_call_method, just_ref
// ---------------------------------------------------------------------------
static JustStatus host_heal(JustCallContext* ctx) {
    JustValue target = just_arg(ctx, 0);
    double amount = just_arg_opt_num(ctx, 1, 10.0);
    if (amount < 0.0) {
        return just_fail(ctx, "heal amount must be >= 0");
    }
    double hp = just_as_num(just_table_get(ctx->vm, target, "hp"), 0.0);
    double next_hp = hp + amount;
    (void)just_table_set(ctx->vm, target, "hp", just_num(next_hp));
    return just_ok(ctx, just_num(next_hp));
}

static void test_value_handle_api(void) {
    JustVM* vm = just_open(nullptr);
    assert(vm != nullptr);

    just_bind(vm, "heal", host_heal);

    JustValue player = just_table(vm);
    assert(just_table_set(vm, player, "hp", just_num(50.0)));
    assert(just_table_set(vm, player, "name", just_str(vm, "Hero")));
    just_set_global(vm, "Player", player);

    JustCallResult r1 = just_eval(
        vm,
        "function Player:on_damage(dmg) {\n"
        "    self.hp -= dmg\n"
        "    return self.hp\n"
        "}\n"
        "return heal(Player, 25)\n"
    );
    assert(r1.ok && r1.code == JUST_RESULT_OK);
    assert(just_as_num(r1.value, 0.0) == 75.0);

    // Call method from C without manual stack management
    JustValue p = just_get_global(vm, "Player");
    JustValue dmg_args[1] = { just_num(20.0) };
    JustCallResult r2 = just_call_method(vm, p, "on_damage", 1, dmg_args);
    assert(r2.ok && just_as_num(r2.value, 0.0) == 55.0);

    // Error propagation from host function
    JustCallResult r_err = just_eval(vm, "return heal(Player, -5)");
    assert(!r_err.ok && r_err.code == JUST_RESULT_RUNTIME_ERROR);
    assert(r_err.error != nullptr && strstr(r_err.error, "heal amount must be >= 0") != nullptr);

    // GC pinning with just_ref / just_ref_get / just_unref
    JustValue pinned_tbl = just_table(vm);
    assert(just_table_set_index(vm, pinned_tbl, 0, just_str(vm, "kept-alive")));
    JustRef ref = just_ref(vm, pinned_tbl);
    assert(ref != JUST_REF_NONE);

    JustCallResult r_gc = just_eval(vm, "collectgarbage(); collectgarbage(); return true");
    assert(r_gc.ok);

    JustValue recovered = just_ref_get(vm, ref);
    assert(just_is_table(recovered));
    assert(strcmp(just_as_str(just_table_get_index(vm, recovered, 0), ""), "kept-alive") == 0);
    just_unref(vm, ref);
    assert(just_is_nil(just_ref_get(vm, ref)));

    just_close(vm);
    printf("  [ok] Value/Handle API, just_bind, just_call_method & just_ref GC pinning\n");
}

// ---------------------------------------------------------------------------
// 2. Declarative Host Userdata + GC Destructor
// ---------------------------------------------------------------------------
typedef struct {
    int id;
    double x;
    double y;
} TestEntity;

static int g_destroyed_entities = 0;
static JustUserdataTypeId g_entity_type = JUST_USERDATA_TYPE_INVALID;

static void entity_destructor(void* ptr) {
    TestEntity* e = (TestEntity*)ptr;
    g_destroyed_entities++;
    free(e);
}

static JustStatus entity_move(JustCallContext* ctx) {
    TestEntity* e = (TestEntity*)just_check_userdata(ctx, 0, g_entity_type);
    if (e == nullptr) return JUST_ERR;
    e->x += just_arg_opt_num(ctx, 1, 0.0);
    e->y += just_arg_opt_num(ctx, 2, 0.0);
    return just_ok(ctx, just_num(e->x + e->y));
}

static JustStatus entity_get_id(JustCallContext* ctx) {
    TestEntity* e = (TestEntity*)just_check_userdata(ctx, 0, g_entity_type);
    if (e == nullptr) return JUST_ERR;
    return just_ok(ctx, just_num((double)e->id));
}

static JustStatus entity_tostring(JustCallContext* ctx) {
    TestEntity* e = (TestEntity*)just_check_userdata(ctx, 0, g_entity_type);
    if (e == nullptr) return JUST_ERR;
    char buf[64];
    snprintf(buf, sizeof(buf), "Entity#%d(%.0f,%.0f)", e->id, e->x, e->y);
    return just_ok(ctx, just_str(ctx->vm, buf));
}

static JustStatus entity_eq(JustCallContext* ctx) {
    TestEntity* a = (TestEntity*)just_as_userdata(just_arg(ctx, 0), g_entity_type);
    TestEntity* b = (TestEntity*)just_as_userdata(just_arg(ctx, 1), g_entity_type);
    return just_ok(ctx, just_bool(a != nullptr && b != nullptr && a->id == b->id));
}

static void test_declarative_userdata(void) {
    g_destroyed_entities = 0;
    JustVM* vm = just_open(nullptr);

    static const JustMethodDef METHODS[] = {
        { "Move", entity_move },
        { "GetId", entity_get_id },
        { nullptr, nullptr },
    };
    static const JustMethodDef METAMETHODS[] = {
        { "__tostring", entity_tostring },
        { "__eq", entity_eq },
        { nullptr, nullptr },
    };
    static const JustUserdataType ENTITY_DEF = {
        .name = "Entity",
        .destructor = entity_destructor,
        .methods = METHODS,
        .metamethods = METAMETHODS,
    };

    g_entity_type = just_register_type(vm, &ENTITY_DEF);
    assert(g_entity_type != JUST_USERDATA_TYPE_INVALID);

    TestEntity* e1 = (TestEntity*)malloc(sizeof(TestEntity));
    *e1 = (TestEntity){ .id = 7, .x = 1.0, .y = 2.0 };
    TestEntity* e2 = (TestEntity*)malloc(sizeof(TestEntity));
    *e2 = (TestEntity){ .id = 7, .x = 9.0, .y = 9.0 };

    just_set_global(vm, "ent1", just_new_userdata(vm, g_entity_type, e1));
    just_set_global(vm, "ent2", just_new_userdata(vm, g_entity_type, e2));

    JustCallResult r = just_eval(
        vm,
        "assert(type(ent1) == 'userdata')\n"
        "assert(typeof(ent1) == 'Entity')\n"
        "assert(getmetatable(ent1) == 'locked')\n"
        "assert(ent1:GetId() == 7)\n"
        "assert(ent1:Move(3, 4) == 10)\n"
        "assert(tostring(ent1) == 'Entity#7(4,6)')\n"
        "assert(ent1 == ent2)\n"
        "ent1 = nil\n"
        "ent2 = nil\n"
        "collectgarbage()\n"
        "return 'ud-ok'\n"
    );
    assert(r.ok && strcmp(just_as_str(r.value, ""), "ud-ok") == 0);
    assert(g_destroyed_entities == 2);

    just_close(vm);
    printf("  [ok] Declarative JustUserdata (methods, metamethods, typeof, GC destructor)\n");
}

// ---------------------------------------------------------------------------
// 3. Layer 1: Capability Sandbox, on_print, on_require, Path Traversal Jail
// ---------------------------------------------------------------------------
typedef struct {
    char print_buf[256];
    size_t print_len;
} SandboxCapture;

static void capture_print(void* userdata, const char* text, size_t len) {
    SandboxCapture* cap = (SandboxCapture*)userdata;
    size_t avail = sizeof(cap->print_buf) - 1 - cap->print_len;
    size_t n = len < avail ? len : avail;
    if (n > 0) {
        memcpy(cap->print_buf + cap->print_len, text, n);
        cap->print_len += n;
        cap->print_buf[cap->print_len] = '\0';
    }
}

static bool virtual_require(void* userdata, const char* specifier, char** out_source) {
    (void)userdata;
    if (strcmp(specifier, "virtual/math_extra") == 0) {
        const char* code = "public function triple(x) { return x * 3 }\n";
        size_t len = strlen(code);
        char* copy = (char*)malloc(len + 1);
        memcpy(copy, code, len + 1);
        *out_source = copy;
        return true;
    }
    return false;
}

static void test_capability_sandbox(void) {
    SandboxCapture cap = {0};
    JustVMConfig cfg = just_config_sandbox();
    cfg.on_print = capture_print;
    cfg.on_require = virtual_require;
    cfg.userdata = &cap;

    JustVM* vm = just_open(&cfg);

    // Safe operations + virtual require + on_print work
    JustCallResult r_ok = just_eval(
        vm,
        "os := require('std/os')\n"
        "assert(os.clock() >= 0)\n"
        "vmod := require('virtual/math_extra')\n"
        "print('res=' .. vmod.triple(14))\n"
        "return vmod.triple(14)\n"
    );
    assert(r_ok.ok && just_as_num(r_ok.value, 0.0) == 42.0);
    assert(strcmp(cap.print_buf, "res=42") == 0);

    // Denied capabilities
    JustCallResult r_io = just_eval(vm, "io := require('std/io')");
    assert(!r_io.ok && strstr(r_io.error, "sandbox") != nullptr);

    JustCallResult r_env = just_eval(vm, "os := require('std/os'); return os.getenv('PATH')");
    assert(!r_env.ok && strstr(r_env.error, "sandbox") != nullptr);

    JustCallResult r_exit = just_eval(vm, "os := require('std/os'); os.exit(1)");
    assert(!r_exit.ok && strstr(r_exit.error, "sandbox") != nullptr);

    JustCallResult r_fs = just_eval(vm, "m := require('./vec')");
    assert(!r_fs.ok && strstr(r_fs.error, "sandbox") != nullptr);

    just_close(vm);

    // Path traversal jail when allow_require_fs = true
    JustVMConfig jail_cfg = just_config_sandbox();
    jail_cfg.allow_require_fs = true;
    jail_cfg.project_root = "tests/modules";
    JustVM* jvm = just_open(&jail_cfg);

    JustCallResult r_in = just_eval(jvm, "vec := require('./vec'); return vec.Vec(3, 4).x");
    assert(r_in.ok && just_as_num(r_in.value, 0.0) == 3.0);

    JustCallResult r_esc = just_eval(jvm, "x := require('../scripts/01_arithmetic_bitwise')");
    assert(!r_esc.ok && strstr(r_esc.error, "escapes sandbox") != nullptr);

    just_close(jvm);
    printf("  [ok] Capability sandbox, on_print/on_require hooks & path traversal jail\n");
}

// ---------------------------------------------------------------------------
// 4. Layer 2 & 3: Fuel, Timeout, Async Interrupt, Uncatchable, Bomb Guards & OOM
// ---------------------------------------------------------------------------
static void* interrupt_thread_fn(void* arg) {
    JustVM* vm = (JustVM*)arg;
    struct timespec ts = { .tv_sec = 0, .tv_nsec = 30 * 1000 * 1000 }; // 30 ms
    nanosleep(&ts, nullptr);
    just_interrupt(vm);
    return nullptr;
}

static void test_execution_safety_limits(void) {
    // 4a. Instruction limit & uncatchable by pcall / xpcall
    {
        JustVMConfig cfg = just_config_sandbox();
        cfg.max_instructions = 2000;
        JustVM* vm = just_open(&cfg);

        JustCallResult r = just_eval(
            vm,
            "ok, err := pcall(function() { while (true) {} })\n"
            "return 'must-not-reach'\n"
        );
        assert(!r.ok && r.code == JUST_RESULT_TIMEOUT);
        assert(strstr(r.error, "Instruction limit") != nullptr);
        just_close(vm);
    }

    // 4b. Wall-clock timeout
    {
        JustVMConfig cfg = just_config_sandbox();
        cfg.max_instructions = 0; // test wall-clock timeout directly
        cfg.timeout_seconds = 0.03;
        JustVM* vm = just_open(&cfg);

        JustCallResult r = just_eval(vm, "while (true) {}");
        assert(!r.ok && r.code == JUST_RESULT_TIMEOUT);
        assert(strstr(r.error, "timeout") != nullptr);
        just_close(vm);
    }

    // 4c. Thread-safe atomic interrupt from another thread
    {
        JustVMConfig cfg = just_config_sandbox();
        cfg.max_instructions = 0;
        cfg.timeout_seconds = 5.0;
        JustVM* vm = just_open(&cfg);

        pthread_t tid;
        assert(pthread_create(&tid, nullptr, interrupt_thread_fn, vm) == 0);
        JustCallResult r = just_eval(vm, "while (true) {}");
        pthread_join(tid, nullptr);

        assert(!r.ok && r.code == JUST_RESULT_INTERRUPTED);
        assert(strstr(r.error, "interrupted") != nullptr);
        just_close(vm);
    }

    // 4d. String bomb & Table bomb & Task quota guards
    {
        JustVMConfig cfg = just_config_sandbox();
        cfg.max_string_length = 256;
        cfg.max_table_entries = 16;
        cfg.max_tasks = 3;
        cfg.max_wait_seconds = 0.05;
        JustVM* vm = just_open(&cfg);

        JustCallResult r_str = just_eval(
            vm,
            "s := 'aaaaaaaa'\n"
            "for i = 0, 10 { s = s .. s }\n"
        );
        assert(!r_str.ok && strstr(r_str.error, "String length limit") != nullptr);

        JustCallResult r_rep = just_eval(vm, "str := require('std/string'); return str.repeat('x', 500)");
        assert(!r_rep.ok && strstr(r_rep.error, "String length limit") != nullptr);

        JustCallResult r_tbl = just_eval(
            vm,
            "t := {}\n"
            "for i = 0, 32 { t[i] = i }\n"
        );
        assert(!r_tbl.ok && strstr(r_tbl.error, "Table entry limit") != nullptr);

        JustCallResult r_wait = just_eval(vm, "task := require('std/task'); task.wait(5.0)");
        assert(!r_wait.ok && strstr(r_wait.error, "sandbox limit") != nullptr);

        JustCallResult r_fork = just_eval(
            vm,
            "task := require('std/task')\n"
            "for i = 0, 10 { task.defer(function() {}) }\n"
        );
        assert(!r_fork.ok && strstr(r_fork.error, "Task scheduler limit") != nullptr);

        just_close(vm);
    }

    // 4e. Hard heap cap (OOM) — uncatchable by pcall, zero crash
    {
        JustVMConfig cfg = just_config_sandbox();
        cfg.max_memory_bytes = 256u * 1024u;
        cfg.max_instructions = 0;
        JustVM* vm = just_open(&cfg);

        JustCallResult r = just_eval(
            vm,
            "ok, err := pcall(function() {\n"
            "    keep := []\n"
            "    for i = 0, 10000 {\n"
            "        keep[i] = { a: i, b: i + 1, c: i + 2, d: i + 3 }\n"
            "    }\n"
            "})\n"
            "return 'must-not-catch-oom'\n"
        );
        assert(!r.ok && r.code == JUST_RESULT_OOM);
        assert(strstr(r.error, "Memory limit") != nullptr);
        just_close(vm);
    }

    printf("  [ok] Fuel, timeout, atomic interrupt, bomb guards & uncatchable OOM\n");
}

static void test_public_analyzer_c_api(void) {
    // 1. Nested shape hover, completion, cross-file definition & exports hash via public justscript.h ONLY
    const char* src =
        "vec := require('./vec')\n"
        "public player := { pos: vec.Vec(1, 2), stats: { hp: 100, mp: 50 } }\n"
        "player.stats.\n"
        "const LOCKED = 1\n"
        "LOCKED = 2\n";

    JustAnalysis* a = just_analyze(src, "tests/modules/main.jus", "tests/modules");
    assert(a != nullptr);
    assert(just_analysis_error_count(a) >= 2); // trailing '.' + const reassign
    assert(just_analysis_exports_hash(a) != 0);

    bool found_const_err = false;
    for (size_t i = 0; i < just_analysis_diag_count(a); i++) {
        JustDiagInfo d;
        assert(just_analysis_get_diag(a, i, &d));
        if (d.severity == JUST_DIAG_SEVERITY_ERROR && strstr(d.message, "const") != nullptr) {
            found_const_err = true;
        }
    }
    assert(found_const_err);

    char hover_buf[256];
    assert(just_analysis_hover(a, "player.stats.hp", hover_buf, sizeof(hover_buf)));
    assert(strcmp(hover_buf, "number") == 0);

    JustLocationInfo loc;
    assert(just_analysis_definition(a, "vec.Vec", &loc));
    assert(loc.file != nullptr && strstr(loc.file, "vec.jus") != nullptr && loc.line > 0);

    // Mid-typing completion on line 3 (`player.stats.`)
    JustCompletionInfo items[32];
    size_t n = just_analysis_complete_at_line(a, 3, items, 32);
    bool has_hp = false, has_mp = false;
    for (size_t i = 0; i < n; i++) {
        if (strcmp(items[i].label, "hp") == 0) has_hp = true;
        if (strcmp(items[i].label, "mp") == 0) has_mp = true;
    }
    assert(has_hp && has_mp);
    just_analysis_free_completions(items, n);

    // Explicit chain completion (`player.stats`)
    n = just_analysis_complete(a, "player.stats", false, items, 32);
    assert(n >= 2);
    just_analysis_free_completions(items, n);

    // Document symbols enumeration
    assert(just_analysis_symbol_count(a) >= 3);
    bool saw_player = false;
    for (size_t i = 0; i < just_analysis_symbol_count(a); i++) {
        JustSymbolInfo sym;
        assert(just_analysis_get_symbol(a, i, &sym));
        if (strcmp(sym.name, "player") == 0 && sym.is_public) {
            saw_player = true;
        }
    }
    assert(saw_player);

    just_analysis_destroy(a);
    printf("  [ok] Public Embedded Analyzer C API (diagnostics, symbols, hover, definition, completion)\n");
}

static JustStatus host_double_val(JustCallContext* ctx) {
    int* counter = (int*)just_get_userdata(ctx->vm);
    if (counter != nullptr) (*counter)++;
    double x = just_arg_opt_num(ctx, 0, 0.0);
    return just_ok(ctx, just_num(x * 2.0));
}

static bool sum_table_cb(JustValue key, JustValue val, void* ud) {
    (void)key;
    double* sum = (double*)ud;
    if (just_is_num(val)) *sum += just_as_num(val, 0.0);
    return true;
}

static void test_extended_embedding_apis(void) {
    assert(strcmp(just_version(), "0.1.0") == 0);

    int host_counter = 0;
    JustVMConfig cfg = just_config_sandbox();
    cfg.userdata = &host_counter;
    JustVM* vm = just_open(&cfg);
    assert(vm != nullptr);
    assert(just_get_userdata(vm) == &host_counter);

    // 1. Register a native host module (works even in strict sandbox!)
    JustValue mod = just_table(vm);
    JustRef mod_ref = just_ref(vm, mod);
    JustValue fn_val = just_new_fn(vm, "dbl", host_double_val);
    assert(just_is_func(fn_val));
    assert(just_table_set(vm, just_ref_get(vm, mod_ref), "dbl", fn_val));
    assert(just_table_freeze(just_ref_get(vm, mod_ref)));
    assert(just_table_is_frozen(just_ref_get(vm, mod_ref)));
    assert(just_register_module(vm, "engine/math", just_ref_get(vm, mod_ref)));
    just_unref(vm, mod_ref);

    // 2. Precompile once & call multiple times
    JustCallResult comp = just_compile(vm, "m := require('engine/math'); return m.dbl(21)", "compiled.jus");
    assert(comp.ok && just_is_func(comp.value));
    JustRef chunk_ref = just_ref(vm, comp.value);
    for (int i = 0; i < 3; i++) {
        JustCallResult r = just_call(vm, just_ref_get(vm, chunk_ref), 0, nullptr);
        assert(r.ok && just_as_num(r.value, 0.0) == 42.0);
    }
    assert(host_counter == 3);
    just_unref(vm, chunk_ref);

    // 3. Binary-safe strings, typeof, equals, table len/count/delete/foreach & metatables
    const char bin_data[5] = { 'a', '\0', 'b', 'c', '\0' };
    JustValue bstr = just_str_len(vm, bin_data, 4);
    size_t blen = 0;
    const char* bptr = just_as_str_len(bstr, &blen);
    assert(bptr != nullptr && blen == 4 && bptr[2] == 'b');
    assert(just_equals(just_num(10.0), just_num(10.0)));
    assert(!just_equals(just_num(10.0), just_num(11.0)));

    JustValue tbl = just_table(vm);
    JustRef tbl_ref = just_ref(vm, tbl);
    assert(just_table_set_index(vm, just_ref_get(vm, tbl_ref), 0, just_num(10)));
    assert(just_table_set_index(vm, just_ref_get(vm, tbl_ref), 1, just_num(20)));
    assert(just_table_set(vm, just_ref_get(vm, tbl_ref), "extra", just_num(5)));
    assert(just_table_set(vm, just_ref_get(vm, tbl_ref), "drop", just_num(99)));
    assert(just_table_len(just_ref_get(vm, tbl_ref)) == 2);
    assert(just_table_count(just_ref_get(vm, tbl_ref)) == 4);
    assert(just_table_delete(vm, just_ref_get(vm, tbl_ref), "drop"));
    assert(just_table_count(just_ref_get(vm, tbl_ref)) == 3);
    double iter_sum = 0.0;
    just_table_foreach(just_ref_get(vm, tbl_ref), sum_table_cb, &iter_sum);
    assert(iter_sum == 35.0);

    JustValue mt = just_table(vm);
    JustRef mt_ref = just_ref(vm, mt);
    assert(just_table_set(vm, just_ref_get(vm, mt_ref), "__type", just_str(vm, "CustomBox")));
    assert(just_set_metatable(just_ref_get(vm, tbl_ref), just_ref_get(vm, mt_ref)));
    assert(just_equals(just_get_metatable(just_ref_get(vm, tbl_ref)), just_ref_get(vm, mt_ref)));
    assert(strcmp(just_typeof(vm, just_ref_get(vm, tbl_ref)), "CustomBox") == 0);
    just_unref(vm, mt_ref);
    just_unref(vm, tbl_ref);

    // 4. GC stats & collect, interrupt clear, last_error, scheduler drain
    JustGCStats st_before = just_gc_stats(vm);
    assert(st_before.bytes_allocated > 0);
    just_gc_collect(vm);
    JustGCStats st_after = just_gc_stats(vm);
    assert(st_after.collections > st_before.collections);

    just_interrupt(vm);
    just_clear_interrupt(vm);
    JustCallResult ok_after = just_eval(vm, "return 7");
    assert(ok_after.ok && just_as_num(ok_after.value, 0.0) == 7.0);

    JustCallResult drain = just_scheduler_drain(vm);
    assert(drain.ok && !just_scheduler_has_pending(vm));

    // 5. Eval from file
    const char* tmp_script = "/tmp/just_embed_eval_file.jus";
    FILE* f = fopen(tmp_script, "wb");
    assert(f != nullptr);
    fprintf(f, "x := 100\nreturn x + 23\n");
    fclose(f);
    JustCallResult fr = just_eval_file(vm, tmp_script);
    assert(fr.ok && just_as_num(fr.value, 0.0) == 123.0);
    (void)remove(tmp_script);

    just_close(vm);
    printf("  [ok] Extended Embedding C API (modules, precompile, table foreach/mt, GC, scheduler, file)\n");
}

int main(void) {
    printf("Running Milestone 12 Embedding C API & Sandbox Safety tests:\n");
    test_value_handle_api();
    test_declarative_userdata();
    test_capability_sandbox();
    test_execution_safety_limits();
    test_public_analyzer_c_api();
    test_extended_embedding_apis();
    printf("[PASS] All Milestone 12 Embedding & Sandbox Safety tests passed (C23).\n");
    return 0;
}
