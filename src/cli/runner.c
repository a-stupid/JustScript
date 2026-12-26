#include "cli.h"

#include <stdio.h>
#include <stdlib.h>

#include "arena.h"
#include "ast.h"
#include "chunk.h"
#include "compiler.h"
#include "parser.h"
#include "path_utils.h"

void just_cli_disassemble_function(const JustObjFunction* fn) {
    if (fn == nullptr) {
        return;
    }
    const char* name = fn->name != nullptr ? fn->name->chars : "<script>";
    just_chunk_disassemble(&fn->chunk, name);
    for (size_t i = 0; i < fn->chunk.constants.count; i++) {
        JustValue c = fn->chunk.constants.values[i];
        if (JUST_IS_FUNCTION(c)) {
            just_cli_disassemble_function(JUST_AS_FUNCTION(c));
        }
    }
}

void just_cli_print_gc_stats(const JustVM* vm) {
    printf("[gc-stats] collections=%zu bytes_allocated=%zu next_gc=%zu\n",
           vm->heap.gc_collections,
           vm->heap.bytes_allocated,
           vm->heap.next_gc);
}

static bool is_printable_repl_expr(const JustExpr* expr) {
    if (expr == nullptr) {
        return false;
    }
    return expr->kind != EXPR_ASSIGN && expr->kind != EXPR_SET_INDEX;
}

JustInterpretResult just_cli_run_source(
    JustVM* vm,
    const char* source,
    const char* module_dir,
    const JustCliOptions* opts,
    bool repl_expr_mode,
    JustValue* out_result,
    bool* out_was_expr
) {
    if (out_was_expr != nullptr) {
        *out_was_expr = false;
    }
    vm->error_message[0] = '\0';

    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(source, &arena, &program);
    if (parse_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", parse_res.error_message);
        just_arena_free(&arena);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    // In REPL mode, automatically return the value of a standalone expression.
    if (repl_expr_mode && program.count == 1 && program.head != nullptr &&
        program.head->kind == STMT_EXPR && is_printable_repl_expr(program.head->as.expr)) {
        JustExpr* expr = program.head->as.expr;
        JustExpr** vals = (JustExpr**)just_arena_alloc(&arena, sizeof(JustExpr*));
        vals[0] = expr;
        program.head->kind = STMT_RETURN;
        program.head->as.return_stmt.values = vals;
        program.head->as.return_stmt.value_count = 1;
        if (out_was_expr != nullptr) {
            *out_was_expr = true;
        }
    }

    if (opts != nullptr && opts->dump_ast) {
        just_ast_dump_program(&program);
    }

    const char* source_name = "<script>";
    if (repl_expr_mode) {
        source_name = "<repl>";
    } else if (opts != nullptr && opts->file_path != nullptr) {
        source_name = opts->file_path;
    } else if (opts != nullptr && opts->eval_code != nullptr) {
        source_name = "<eval>";
    }

    JustObjFunction* script_fn = nullptr;
    JustCompileResult comp_res = just_compile_program_named(&vm->heap, &program, source_name, &script_fn);
    just_arena_free(&arena);

    if (comp_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", comp_res.error_message);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    if (opts != nullptr && opts->disasm) {
        just_cli_disassemble_function(script_fn);
    }

    JustInterpretResult res = just_vm_execute_function(vm, script_fn, module_dir, out_result);
    if (opts != nullptr && opts->gc_stats) {
        just_cli_print_gc_stats(vm);
    }
    return res;
}

int just_cli_run_file(JustVM* vm, const JustCliOptions* opts) {
    char* source = just_path_read_file_cstr(opts->file_path, nullptr);
    if (source == nullptr) {
        fprintf(stderr, "just: cannot open file '%s'\n", opts->file_path);
        return 1;
    }

    char dir_buf[1024];
    just_path_extract_dirname(opts->file_path, dir_buf, sizeof(dir_buf));
    if (opts->project_root == nullptr) {
        just_vm_set_project_root(vm, dir_buf);
    }

    JustValue result = JUST_NIL();
    JustInterpretResult status = just_cli_run_source(
        vm, source, dir_buf, opts, false, &result, nullptr
    );
    free(source);

    if (status != JUST_INTERPRET_OK) {
        fprintf(stderr, "%s\n", vm->error_message);
        return status == JUST_INTERPRET_COMPILE_ERROR ? 65 : 70;
    }
    return 0;
}
