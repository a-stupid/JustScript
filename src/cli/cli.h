#ifndef JUST_CLI_H
#define JUST_CLI_H

#include "common.h"
#include "vm.h"

#define JUST_VERSION "0.1.0"

typedef struct {
    bool disasm;
    bool dump_ast;
    bool gc_stats;
    const char* project_root;
    const char* eval_code;
    const char* file_path;
} JustCliOptions;

void just_cli_disassemble_function(const JustObjFunction* fn);
void just_cli_print_gc_stats(const JustVM* vm);

// Runs source code with optional AST dump, bytecode disassembly, and REPL expression auto-return.
[[nodiscard]] JustInterpretResult just_cli_run_source(
    JustVM* vm,
    const char* source,
    const char* module_dir,
    const JustCliOptions* opts,
    bool repl_expr_mode,
    JustValue* out_result,
    bool* out_was_expr
);

[[nodiscard]] int just_cli_run_file(JustVM* vm, const JustCliOptions* opts);
[[nodiscard]] int just_cli_run_repl(JustVM* vm, JustCliOptions* opts);

#endif // JUST_CLI_H
