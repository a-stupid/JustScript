#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

static int run_cmd_capture(const char* cmd, char* out_buf, size_t out_size) {
    FILE* pipe = popen(cmd, "r");
    assert(pipe != nullptr);
    size_t total = 0;
    while (total + 1 < out_size) {
        size_t n = fread(out_buf + total, 1, out_size - 1 - total, pipe);
        if (n == 0) break;
        total += n;
    }
    out_buf[total] = '\0';
    int status = pclose(pipe);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void test_cli_eval_and_flags(void) {
    char out[4096];

    // 1. -e basic evaluation
    int rc = run_cmd_capture("./build/just -e \"print(2 + 3 * 4)\"", out, sizeof(out));
    assert(rc == 0);
    assert(strstr(out, "14") != nullptr);

    // 2. --disasm and --gc-stats with default params + named args
    rc = run_cmd_capture(
        "./build/just --disasm --gc-stats -e \"function add(a = 1, b = 2) { return a + b } print(add(b = 10))\"",
        out,
        sizeof(out)
    );
    assert(rc == 0);
    assert(strstr(out, "OP_CALL_NAMED") != nullptr);
    assert(strstr(out, "11") != nullptr);
    assert(strstr(out, "[gc-stats]") != nullptr);

    // 3. Running a .jus file directly
    rc = run_cmd_capture("./build/just tests/scripts/06_methods_and_named_args.jus", out, sizeof(out));
    assert(rc == 0);

    // 4. Running a module project with --root
    rc = run_cmd_capture(
        "./build/just --root tests/modules tests/modules/main.jus",
        out,
        sizeof(out)
    );
    assert(rc == 0);

    printf("  [ok] CLI file runner, -e, --disasm, --gc-stats, --root\n");
}

static void test_cli_repl_multiline(void) {
    char out[4096];
    const char* cmd =
        "printf 'x := 10\\n"
        "function add_x(n = 1) {\\n"
        "  return x + n\\n"
        "}\\n"
        "add_x(n = 5)\\n"
        ".gc\\n"
        ".exit\\n' | ./build/just";

    int rc = run_cmd_capture(cmd, out, sizeof(out));
    assert(rc == 0);
    assert(strstr(out, "JustScript") != nullptr);
    assert(strstr(out, "15") != nullptr);
    assert(strstr(out, "[gc-stats]") != nullptr);

    printf("  [ok] Interactive multi-line REPL & .gc/.exit commands\n");
}

int main(void) {
    printf("Running Milestone 8 CLI & REPL tests:\n");
    test_cli_eval_and_flags();
    test_cli_repl_multiline();
    printf("[PASS] All Milestone 8 CLI & REPL tests passed (C23).\n");
    return 0;
}
