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

static void test_analyzer_diagnostics_and_shapes(void) {
    // 1. Clean code with table shape + metatable tracking
    const char* clean_src =
        "math := require('std/math')\n"
        "vec_mt := {}\n"
        "vec_mt.__type = 'Vec2'\n"
        "vec_mt.__index = vec_mt\n"
        "function vec_mt:len_sq() { return self.x * self.x + self.y * self.y }\n"
        "v := setmetatable({ x: 3, y: 4 }, vec_mt)\n"
        "ok1, _ := pcall(function() { return math.sqrt(v:len_sq()) })\n"
        "ok2, _ := pcall(function() { return ok1 })\n"
        "print(ok2)\n";

    JustAnalysisResult res;
    just_analyze_source(clean_src, nullptr, nullptr, &res);
    assert(res.error_count == 0);
    assert(res.warning_count == 0);

    const JustAnalyzedSymbol* sym_v = just_analysis_find_symbol(&res, "v");
    assert(sym_v != nullptr);
    assert(sym_v->field_count == 2);
    assert(sym_v->metatable_name != nullptr && strcmp(sym_v->metatable_name, "vec_mt") == 0);

    const JustAnalyzedSymbol* sym_mt = just_analysis_find_symbol(&res, "vec_mt");
    assert(sym_mt != nullptr);
    assert(sym_mt->type_hint != nullptr && strcmp(sym_mt->type_hint, "Vec2") == 0);
    bool has_len_sq = false;
    for (size_t i = 0; i < sym_mt->field_count; i++) {
        if (strcmp(sym_mt->fields[i], "len_sq") == 0) has_len_sq = true;
    }
    assert(has_len_sq);
    just_analysis_free(&res);

    // 2. Error detection: const reassign, readonly mutate, undefined var, duplicate :=, unused var, bad std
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

    printf("  [ok] Static analyzer diagnostics, shapes & metatable tracking\n");
}

static void test_just_check_cli(void) {
    // Check all real benchmark scripts (should pass with 0 errors)
    int rc = system("./build/just check bench > /dev/null 2>&1");
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);

    // Check a broken temp file (should fail with exit code 1)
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
    send_lsp_msg(
        in,
        "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
        "\"uri\":\"file:///tmp/demo.jus\",\"languageId\":\"justscript\",\"version\":1,"
        "\"text\":\"vec_mt := {}\\nvec_mt.__type = \\\"Vec2\\\"\\nfunction vec_mt:dot(o) { return self.x * o.x }\\nv := setmetatable({ x: 1, y: 2 }, vec_mt)\\nprint(v.x)\\n\"}}}"
    );
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/hover\",\"params\":{\"textDocument\":{\"uri\":\"file:///tmp/demo.jus\"},\"position\":{\"line\":3,\"character\":0}}}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/definition\",\"params\":{\"textDocument\":{\"uri\":\"file:///tmp/demo.jus\"},\"position\":{\"line\":4,\"character\":6}}}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/completion\",\"params\":{\"textDocument\":{\"uri\":\"file:///tmp/demo.jus\"},\"position\":{\"line\":4,\"character\":8}}}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"shutdown\",\"params\":null}");
    send_lsp_msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\",\"params\":null}");
    fclose(in);

    int rc = system("./build/just-ls < /tmp/just_ls_req.txt > /tmp/just_ls_resp.txt");
    assert(WIFEXITED(rc) && WEXITSTATUS(rc) == 0);

    FILE* rf = fopen(resp_path, "rb");
    assert(rf != nullptr);
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, rf);
    buf[n] = '\0';
    fclose(rf);

    // Verify initialize response, publishDiagnostics, hover (Vec2), definition (line 3), and completion (x, y, dot)!
    assert(strstr(buf, "\"just-ls\"") != nullptr);
    assert(strstr(buf, "textDocument/publishDiagnostics") != nullptr);
    assert(strstr(buf, "Vec2") != nullptr);
    assert(strstr(buf, "\"line\":3") != nullptr);
    assert(strstr(buf, "\"label\":\"dot\"") != nullptr);
    assert(strstr(buf, "\"id\":5") != nullptr);

    (void)remove(req_path);
    (void)remove(resp_path);

    printf("  [ok] LSP server `just-ls` (initialize, diagnostics, hover, definition, completion, shutdown)\n");
}

int main(void) {
    printf("Running Milestone 13 Optimization & Tooling tests:\n");
    test_nan_boxing_size();
    test_analyzer_diagnostics_and_shapes();
    test_just_check_cli();
    test_just_ls_protocol();
    printf("[PASS] All Milestone 13 Optimization & Tooling tests passed (C23).\n");
    return 0;
}
