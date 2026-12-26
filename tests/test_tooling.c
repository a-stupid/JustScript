#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "analyzer.h"
#include "value.h"

static void test_nan_boxing_size(void) {
    static_assert(sizeof(JustValue) == 8, "JustValue must be 8 bytes (64-bit NaN-boxed)");
    assert(JUST_IS_NIL(JUST_NIL()));
    assert(JUST_IS_BOOL(JUST_BOOL(true)) && JUST_AS_BOOL(JUST_BOOL(true)) == true);
    assert(JUST_IS_BOOL(JUST_BOOL(false)) && JUST_AS_BOOL(JUST_BOOL(false)) == false);
    assert(JUST_IS_NUMBER(JUST_NUMBER(3.14)) && JUST_AS_NUMBER(JUST_NUMBER(3.14)) == 3.14);
    assert(JUST_IS_NUMBER(JUST_NUMBER(0.0 / 0.0)));
    assert(!just_values_equal(JUST_NUMBER(0.0 / 0.0), JUST_NUMBER(0.0 / 0.0)));
    assert(just_values_equal(JUST_NUMBER(-0.0), JUST_NUMBER(0.0)));
    printf("  [ok] 64-bit NaN-boxing (sizeof(JustValue) == 8)\n");
}

static void test_recursive_shapes_interprocedural_and_narrowing(void) {
    const char* src =
        "math := require('std/math')\n"
        "tbl := require('std/table')\n"
        "vec_mt := {}\n"
        "vec_mt.__type = 'Vec2'\n"
        "vec_mt.__index = vec_mt\n"
        "function vec_mt:len_sq() { return self.x * self.x + self.y * self.y }\n"
        "function make_vec(x, y) { return setmetatable({ x: x, y: y }, vec_mt) }\n"
        "game := {\n"
        "    world: {\n"
        "        players: [\n"
        "            { name: 'Hero', pos: make_vec(3, 4), stats: { hp: 100, buffs: [{ id: 'haste', sec: 5 }] } }\n"
        "        ]\n"
        "    }\n"
        "}\n"
        "p := game.world.players[0]\n"
        "cloned := tbl.clone(p)\n"
        "for _, b in ipairs(p.stats.buffs) {\n"
        "    print(b.id, b.sec)\n"
        "}\n"
        "maybe := nil\n"
        "maybe = { ok: true }\n"
        "if (maybe != nil) {\n"
        "    print(maybe.ok)\n"
        "}\n"
        "print(math.lerp(0, 10, 0.5), cloned.stats.hp)\n";

    JustAnalysisResult res;
    just_analyze_source(src, nullptr, nullptr, &res);
    assert(res.error_count == 0);
    assert(res.warning_count == 0);

    // 1. Deep 5-level nested table + array element resolution
    JustShapeId id_shape = just_analysis_resolve_chain(
        &res, "game.world.players[0].stats.buffs[0].id", nullptr, nullptr
    );
    assert(id_shape == res.shapes.string_id);

    JustShapeId sec_shape = just_analysis_resolve_chain(
        &res, "game.world.players[0].stats.buffs[0].sec", nullptr, nullptr
    );
    assert(sec_shape == res.shapes.number_id);

    // 2. Interprocedural factory return shape + metatable method lookup
    JustShapeId pos_shape = just_analysis_resolve_chain(&res, "p.pos", nullptr, nullptr);
    char pos_fmt[256];
    just_shape_format(&res.shapes, pos_shape, pos_fmt, sizeof(pos_fmt), 0);
    assert(strstr(pos_fmt, "Vec2") != nullptr);

    JustCompletionItem items[32];
    size_t mcount = just_shape_collect_completions(&res.shapes, pos_shape, true, items, 32);
    bool has_len_sq = false;
    for (size_t i = 0; i < mcount; i++) {
        if (strcmp(items[i].label, "len_sq") == 0) has_len_sq = true;
    }
    assert(has_len_sq);
    just_completion_items_free(items, mcount);

    // 3. Call-site instantiation (`tbl.clone(p)` preserves nested shape of `p`)
    JustShapeId cloned_hp = just_analysis_resolve_chain(&res, "cloned.stats.hp", nullptr, nullptr);
    assert(cloned_hp == res.shapes.number_id);

    // 4. Built-in std/math shape
    JustShapeId lerp_s = just_analysis_resolve_chain(&res, "math.lerp", nullptr, nullptr);
    assert(lerp_s != JUST_SHAPE_UNKNOWN && res.shapes.items[lerp_s].kind == SHAPE_FUNCTION);

    // 5. String primitive methods via `p.name`
    JustShapeId name_s = just_analysis_resolve_chain(&res, "p.name", nullptr, nullptr);
    size_t smcount = just_shape_collect_completions(&res.shapes, name_s, true, items, 32);
    bool has_upper = false;
    for (size_t i = 0; i < smcount; i++) {
        if (strcmp(items[i].label, "upper") == 0) has_upper = true;
    }
    assert(has_upper);
    just_completion_items_free(items, smcount);

    just_analysis_free(&res);
    printf("  [ok] 5-level nested shapes, interprocedural returns, call-site clone & stdlib stubs\n");
}

static void test_tolerant_parser_and_cross_file_require(void) {
    // 1. Mid-typing `game.stats.` should STILL recover and record incomplete site with exact shape!
    const char* partial_src =
        "game := { stats: { hp: 100, mp: 50 } }\n"
        "game.stats.\n"
        "after_var := 42\n"
        "print(after_var)\n";

    JustAnalysisResult res;
    just_analyze_source(partial_src, nullptr, nullptr, &res);
    assert(res.error_count >= 1); // syntax error reported
    assert(res.incomplete_count >= 1);
    assert(res.incomplete_sites[0].line == 2);
    assert(res.incomplete_sites[0].receiver_shape != JUST_SHAPE_UNKNOWN);
    // Later lines were STILL parsed and analyzed!
    const JustAnalyzedSymbol* after = just_analysis_find_symbol(&res, "after_var");
    assert(after != nullptr && after->shape == res.shapes.number_id);

    JustCompletionItem items[32];
    size_t n = just_shape_collect_completions(&res.shapes, res.incomplete_sites[0].receiver_shape, false, items, 32);
    bool has_hp = false, has_mp = false;
    for (size_t i = 0; i < n; i++) {
        if (strcmp(items[i].label, "hp") == 0) has_hp = true;
        if (strcmp(items[i].label, "mp") == 0) has_mp = true;
    }
    assert(has_hp && has_mp);
    just_completion_items_free(items, n);
    just_analysis_free(&res);

    // 2. Cross-file require("./vec") + exports_hash
    const char* cross_src =
        "vec := require('./vec')\n"
        "public v := vec.Vec(3, 4)\n"
        "print(v)\n";
    just_analyze_source(cross_src, "tests/modules/main.jus", "tests/modules", &res);
    assert(res.error_count == 0);
    assert(res.exports_hash != 0);
    const char* def_file = nullptr;
    int def_line = 0;
    JustShapeId vec_fn = just_analysis_resolve_chain(&res, "vec.Vec", &def_file, &def_line);
    assert(vec_fn != JUST_SHAPE_UNKNOWN);
    assert(def_file != nullptr && strstr(def_file, "vec.jus") != nullptr);
    assert(def_line > 0);
    just_analysis_free(&res);

    // 3. Diagnostics check (const, readonly, undefined, duplicate :=, unused var, bad std)
    const char* bad_src =
        "const PI = 3.14\n"
        "PI = 4\n"
        "readonly cfg = { port: 80 }\n"
        "cfg.port = 90\n"
        "print(nope_var)\n"
        "bad := require('std/does_not_exist')\n"
        "function f() {\n"
        "    a := 1\n"
        "    a := 2\n"
        "    unused_x := 10\n"
        "    return a\n"
        "}\n"
        "print(bad, f())\n";
    just_analyze_source(bad_src, nullptr, nullptr, &res);
    assert(res.error_count >= 5);
    assert(res.warning_count >= 1);
    just_analysis_free(&res);

    printf("  [ok] Error-tolerant parsing, cross-file require() graph & diagnostics\n");
}

static void test_just_check_cli(void) {
    int rc = system("./build/just check bench > /dev/null 2>&1");
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);

    const char* tmp_path = "/tmp/just_check_bad_test.jus";
    FILE* f = fopen(tmp_path, "wb");
    assert(f != nullptr);
    fprintf(f, "const x = 1\nx = 2\n");
    fclose(f);

    int rc_bad = system("./build/just check /tmp/just_check_bad_test.jus > /dev/null 2>&1");
    assert(WIFEXITED(rc_bad) && WEXITSTATUS(rc_bad) == 1);
    (void)remove(tmp_path);

    printf("  [ok] CLI `just check` passes valid files and flags errors\n");
}

static void send_lsp_msg(FILE* out, const char* body) {
    fprintf(out, "Content-Length: %zu\r\n\r\n%s", strlen(body), body);
    fflush(out);
}

static void test_just_ls_protocol(void) {
    const char* req_path = "/tmp/just_ls_req.txt";
    const char* resp_path = "/tmp/just_ls_resp.txt";

    FILE* in = fopen(req_path, "wb");
    assert(in != nullptr);

    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"processId\":null,\"rootUri\":null,\"capabilities\":{}}}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
    // Notice line 4 is mid-typing `game.world.players[0].stats.` (incomplete syntax!)
    send_lsp_msg(
        in,
        "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
        "\"uri\":\"file:///tmp/demo.jus\",\"languageId\":\"justscript\",\"version\":1,"
        "\"text\":\"vec_mt := {}\\nvec_mt.__type = \\\"Vec2\\\"\\nfunction vec_mt:dot(o) { return self.x * o.x }\\nv := setmetatable({ x: 1, y: 2 }, vec_mt)\\ngame := { world: { players: [{ stats: { hp: 100, mp: 50 } }] } }\\ngame.world.players[0].stats.\\n\"}}}"
    );
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/hover\",\"params\":{\"textDocument\":{\"uri\":\"file:///tmp/demo.jus\"},\"position\":{\"line\":3,\"character\":0}}}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/definition\",\"params\":{\"textDocument\":{\"uri\":\"file:///tmp/demo.jus\"},\"position\":{\"line\":3,\"character\":0}}}");
    // Mid-typing nested completion on line 5 (`game.world.players[0].stats.`)!
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/completion\",\"params\":{\"textDocument\":{\"uri\":\"file:///tmp/demo.jus\"},\"position\":{\"line\":5,\"character\":28}}}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"shutdown\",\"params\":null}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\",\"params\":null}");
    fclose(in);

    int rc = system("./build/just-ls < /tmp/just_ls_req.txt > /tmp/just_ls_resp.txt");
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);

    FILE* rf = fopen(resp_path, "rb");
    assert(rf != nullptr);
    char buf[16384];
    size_t n = fread(buf, 1, sizeof(buf) - 1, rf);
    buf[n] = '\0';
    fclose(rf);

    assert(strstr(buf, "\"just-ls\"") != nullptr);
    assert(strstr(buf, "textDocument/publishDiagnostics") != nullptr);
    assert(strstr(buf, "Vec2") != nullptr);
    assert(strstr(buf, "\"line\":3") != nullptr);
    assert(strstr(buf, "\"label\":\"hp\"") != nullptr);
    assert(strstr(buf, "\"label\":\"mp\"") != nullptr);
    assert(strstr(buf, "\"id\":5") != nullptr);

    (void)remove(req_path);
    (void)remove(resp_path);

    printf("  [ok] LSP server `just-ls` (mid-typing nested completion, hover, definition, diagnostics)\n");
}

int main(void) {
    printf("Running Milestones 13-14 Optimization & Hybrid 5-Layer Tooling tests:\n");
    test_nan_boxing_size();
    test_recursive_shapes_interprocedural_and_narrowing();
    test_tolerant_parser_and_cross_file_require();
    test_just_check_cli();
    test_just_ls_protocol();
    printf("[PASS] All Milestones 13-14 Optimization & Tooling tests passed (C23).\n");
    return 0;
}
