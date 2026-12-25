#include "cli.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "lexer.h"

static bool is_blank_line(const char* s) {
    while (*s != '\0') {
        if (!isspace((unsigned char)*s)) {
            return false;
        }
        s++;
    }
    return true;
}

// Counts net unclosed `{`, `(`, `[` using the real lexer (so strings and comments are handled safely).
static int compute_delimiter_depth(const char* src) {
    JustLexer lex;
    just_lexer_init(&lex, src);
    int depth = 0;
    while (true) {
        JustToken tok = just_lexer_next(&lex);
        if (tok.type == TOK_EOF || tok.type == TOK_ERROR) {
            break;
        }
        switch (tok.type) {
            case TOK_LBRACE:
            case TOK_LPAREN:
            case TOK_LBRACKET:
            case TOK_TEMPLATE_HEAD:
                depth++;
                break;
            case TOK_RBRACE:
            case TOK_RPAREN:
            case TOK_RBRACKET:
            case TOK_TEMPLATE_TAIL:
                depth--;
                break;
            default:
                break;
        }
    }
    return depth;
}

static void print_repl_value(JustVM* vm, JustValue val) {
    if (JUST_IS_STRING(val)) {
        printf("\"%s\"\n", JUST_AS_CSTRING(val));
        return;
    }
    JustObjString* s = just_vm_tostring(vm, val);
    if (s != nullptr) {
        printf("%s\n", s->chars);
    } else {
        just_value_print(val);
        printf("\n");
    }
}

static void print_repl_help(void) {
    printf("REPL commands:\n");
    printf("  .help     Show this help message\n");
    printf("  .gc       Run garbage collector and show stats\n");
    printf("  .disasm   Toggle bytecode disassembly\n");
    printf("  .ast      Toggle AST dump\n");
    printf("  .exit     Quit REPL\n");
}

int just_cli_run_repl(JustVM* vm, JustCliOptions* opts) {
    printf("JustScript %s — Just script. No types.\n", JUST_VERSION);
    printf("Type .help for commands, .exit or Ctrl-D to quit.\n");

    char line[4096];
    size_t buf_cap = 4096;
    size_t buf_len = 0;
    char* buf = (char*)malloc(buf_cap);
    if (buf == nullptr) {
        fprintf(stderr, "just: out of memory\n");
        return 1;
    }
    buf[0] = '\0';

    while (true) {
        printf("%s", buf_len == 0 ? "just> " : "... > ");
        fflush(stdout);

        if (fgets(line, sizeof(line), stdin) == nullptr) {
            printf("\n");
            break;
        }

        // Strip trailing newline for single-line meta-command checks
        if (buf_len == 0) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
                line[--len] = '\0';
            }
            if (is_blank_line(line)) {
                continue;
            }
            if (strcmp(line, ".exit") == 0 || strcmp(line, ".quit") == 0) {
                break;
            }
            if (strcmp(line, ".help") == 0) {
                print_repl_help();
                continue;
            }
            if (strcmp(line, ".gc") == 0) {
                just_gc_collect(vm);
                just_cli_print_gc_stats(vm);
                continue;
            }
            if (strcmp(line, ".disasm") == 0) {
                opts->disasm = !opts->disasm;
                printf("disasm: %s\n", opts->disasm ? "on" : "off");
                continue;
            }
            if (strcmp(line, ".ast") == 0) {
                opts->dump_ast = !opts->dump_ast;
                printf("ast: %s\n", opts->dump_ast ? "on" : "off");
                continue;
            }
            // Re-append newline so lexer tracks line numbers cleanly
            line[len] = '\n';
            line[len + 1] = '\0';
        }

        size_t add_len = strlen(line);
        if (buf_len + add_len + 1 > buf_cap) {
            while (buf_len + add_len + 1 > buf_cap) {
                buf_cap *= 2;
            }
            char* grown = (char*)realloc(buf, buf_cap);
            if (grown == nullptr) {
                free(buf);
                fprintf(stderr, "just: out of memory\n");
                return 1;
            }
            buf = grown;
        }
        memcpy(buf + buf_len, line, add_len + 1);
        buf_len += add_len;

        if (compute_delimiter_depth(buf) > 0) {
            continue;
        }

        JustValue result = JUST_NIL();
        bool was_expr = false;
        JustInterpretResult status = just_cli_run_source(
            vm, buf, nullptr, opts, true, &result, &was_expr
        );
        if (status != JUST_INTERPRET_OK) {
            fprintf(stderr, "%s\n", vm->error_message);
        } else if (was_expr && !JUST_IS_NIL(result)) {
            print_repl_value(vm, result);
        }

        buf_len = 0;
        buf[0] = '\0';
    }

    free(buf);
    return 0;
}
