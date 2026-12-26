ifeq ($(origin CC),default)
  CC := clang
endif
STD     ?= -std=c23
WARN    := -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
INC     := \
	-Iinclude \
	-Isrc \
	-Isrc/common \
	-Isrc/ast \
	-Isrc/bytecode \
	-Isrc/compiler \
	-Isrc/vm \
	-Isrc/require \
	-Isrc/stdlib \
	-Isrc/tooling \
	-Isrc/cli
CFLAGS  := $(STD) $(WARN) $(INC)
LDFLAGS := -lm

BUILD_DIR   := build
JUST_BIN    := $(BUILD_DIR)/just
JUST_LS_BIN := $(BUILD_DIR)/just-ls

COMMON_SRCS := \
	src/common/memory.c \
	src/common/arena.c

AST_SRCS := \
	src/ast/lexer.c \
	src/ast/ast.c \
	src/ast/parser.c \
	src/ast/parser_expr.c

BYTECODE_SRCS := \
	src/bytecode/chunk.c

COMPILER_SRCS := \
	src/compiler/compiler.c \
	src/compiler/compiler_expr.c \
	src/compiler/compiler_stmt.c

VM_SRCS := \
	src/vm/value.c \
	src/vm/table.c \
	src/vm/object.c \
	src/vm/gc.c \
	src/vm/vm.c \
	src/vm/vm_meta.c \
	src/vm/vm_exec.c \
	src/vm/vm_builtins.c \
	src/vm/vm_coroutine.c \
	src/vm/vm_scheduler.c

REQUIRE_SRCS := \
	src/require/path_utils.c \
	src/require/resolver.c \
	src/require/require.c

STDLIB_SRCS := \
	src/stdlib/std_math.c \
	src/stdlib/std_string.c \
	src/stdlib/std_table.c \
	src/stdlib/std_io.c \
	src/stdlib/std_os.c \
	src/stdlib/std_json.c \
	src/stdlib/std_coroutine.c \
	src/stdlib/std_task.c \
	src/stdlib/std_debug.c

API_SRCS := \
	src/api/justscript.c

TOOLING_SRCS := \
	src/tooling/shape.c \
	src/tooling/analyzer.c

LSP_SRCS := \
	src/tooling/lsp_main.c

CLI_SRCS := \
	src/cli/runner.c \
	src/cli/repl.c \
	src/cli/main.c

LIB_SRCS := \
	$(COMMON_SRCS) \
	$(AST_SRCS) \
	$(BYTECODE_SRCS) \
	$(COMPILER_SRCS) \
	$(VM_SRCS) \
	$(REQUIRE_SRCS) \
	$(STDLIB_SRCS) \
	$(API_SRCS) \
	$(TOOLING_SRCS)
LIB_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/obj/%.o,$(LIB_SRCS))
CLI_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/obj/%.o,$(CLI_SRCS))
LSP_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/obj/%.o,$(LSP_SRCS))

TEST_BINS := \
	$(BUILD_DIR)/test_core \
	$(BUILD_DIR)/test_vm \
	$(BUILD_DIR)/test_lang \
	$(BUILD_DIR)/test_tables \
	$(BUILD_DIR)/test_scripts \
	$(BUILD_DIR)/test_gc \
	$(BUILD_DIR)/test_modules \
	$(BUILD_DIR)/test_concurrency \
	$(BUILD_DIR)/test_cli \
	$(BUILD_DIR)/test_embed \
	$(BUILD_DIR)/test_tooling

.PHONY: all debug release test test-stress-gc test-asan bench clean

all: debug

debug: CFLAGS += -g -O0
debug: $(JUST_BIN) $(JUST_LS_BIN)

release: CFLAGS += -O2 -DNDEBUG
release: $(JUST_BIN) $(JUST_LS_BIN)

bench: release
	python3 bench/run_bench.py

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(JUST_BIN): $(LIB_OBJS) $(CLI_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(LIB_OBJS) $(CLI_OBJS) -o $@ $(LDFLAGS)

$(JUST_LS_BIN): $(LIB_OBJS) $(LSP_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(LIB_OBJS) $(LSP_OBJS) -o $@ $(LDFLAGS)

test: CFLAGS += -g -O0
test: $(JUST_BIN) $(JUST_LS_BIN) $(TEST_BINS)
	@for t in $(TEST_BINS); do ./$$t || exit 1; done

test-stress-gc: CFLAGS += -g -O1 -DJUST_DEBUG_STRESS_GC
test-stress-gc: clean $(JUST_BIN) $(JUST_LS_BIN) $(TEST_BINS)
	@for t in $(TEST_BINS); do ./$$t || exit 1; done

test-asan: CFLAGS += -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
test-asan: LDFLAGS += -fsanitize=address,undefined
test-asan: clean $(JUST_BIN) $(JUST_LS_BIN) $(TEST_BINS)
	@for t in $(TEST_BINS); do ./$$t || exit 1; done

$(BUILD_DIR)/test_%: $(LIB_OBJS) tests/test_%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(LIB_OBJS) tests/test_$*.c -o $@ $(LDFLAGS)

clean:
	rm -rf $(BUILD_DIR)
