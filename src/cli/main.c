#include "cli.h"
#include "analyzer.h"

#include <stdio.h>
#include <string.h>

static void print_usage(void) {
    printf("Usage: just [options] [file.jus]\n");
    printf("       just check [--root <dir>] <file.jus | dir>...\n\n");
    printf("Options:\n");
    printf("  -e, --eval <code>   Evaluate a JustScript snippet and exit\n");
    printf("  --root <dir>        Set project root directory for self/ and bare packages\n");
    printf("  --disasm            Disassemble compiled bytecode before running\n");
    printf("  --ast               Dump parsed AST before running\n");
    printf("  --gc-stats          Print garbage collector stats after execution\n");
    printf("  -v, --version       Print JustScript version\n");
    printf("  -h, --help          Show this help message\n");
}

int main(int argc, char** argv) {
    if (argc >= 2 && strcmp(argv[1], "check") == 0) {
        const char* root = nullptr;
        const char* paths[256];
        int path_count = 0;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--root") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "just check: --root requires a directory path\n");
                    return 64;
                }
                root = argv[++i];
            } else if (path_count < 256) {
                paths[path_count++] = argv[i];
            }
        }
        if (path_count == 0) {
            fprintf(stderr, "Usage: just check [--root <dir>] <file.jus | dir>...\n");
            return 64;
        }
        return just_cli_check_paths(root, path_count, paths);
    }

    JustCliOptions opts = {0};
    int script_argc = 0;
    char** script_argv = nullptr;

    for (int i = 1; i < argc; i++) {
        const char* arg = argv[i];
        if (strcmp(arg, "--") == 0) {
            if (i + 1 < argc) {
                script_argc = argc - (i + 1);
                script_argv = &argv[i + 1];
            }
            break;
        }
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            print_usage();
            return 0;
        }
        if (strcmp(arg, "-v") == 0 || strcmp(arg, "--version") == 0) {
            printf("JustScript %s\n", JUST_VERSION);
            return 0;
        }
        if (strcmp(arg, "--disasm") == 0) {
            opts.disasm = true;
            continue;
        }
        if (strcmp(arg, "--ast") == 0) {
            opts.dump_ast = true;
            continue;
        }
        if (strcmp(arg, "--gc-stats") == 0) {
            opts.gc_stats = true;
            continue;
        }
        if (strcmp(arg, "-e") == 0 || strcmp(arg, "--eval") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "just: %s requires a code string\n", arg);
                return 64;
            }
            opts.eval_code = argv[++i];
            continue;
        }
        if (strcmp(arg, "--root") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "just: --root requires a directory path\n");
                return 64;
            }
            opts.project_root = argv[++i];
            continue;
        }
        if (arg[0] == '-') {
            fprintf(stderr, "just: unknown option '%s'\n", arg);
            print_usage();
            return 64;
        }
        if (opts.file_path == nullptr) {
            opts.file_path = arg;
            if (i + 1 < argc) {
                script_argc = argc - (i + 1);
                script_argv = &argv[i + 1];
            }
            break;
        }
    }

    JustVM vm;
    just_vm_init(&vm);
    if (opts.project_root != nullptr) {
        just_vm_set_project_root(&vm, opts.project_root);
    }
    if (script_argc > 0 && script_argv != nullptr) {
        just_vm_set_args(&vm, script_argc, script_argv);
    }

    int exit_code = 0;
    if (opts.eval_code != nullptr) {
        JustValue res = JUST_NIL();
        JustInterpretResult status = just_cli_run_source(
            &vm, opts.eval_code, nullptr, &opts, false, &res, nullptr
        );
        if (status != JUST_INTERPRET_OK) {
            fprintf(stderr, "%s\n", vm.error_message);
            exit_code = status == JUST_INTERPRET_COMPILE_ERROR ? 65 : 70;
        }
    } else if (opts.file_path != nullptr) {
        exit_code = just_cli_run_file(&vm, &opts);
    } else {
        exit_code = just_cli_run_repl(&vm, &opts);
    }

    just_vm_free(&vm);
    return exit_code;
}
