ifeq ($(origin CC),default)
  CC := clang
endif
STD     ?= -std=c23
WARN    := -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
CFLAGS  := $(STD) $(WARN) -Isrc
LDFLAGS := -lm

BUILD_DIR := build
CORE_SRCS := \
	src/memory.c \
	src/value.c \
	src/table.c \
	src/object.c \
	src/gc.c \
	src/chunk.c \
	src/lexer.c \
	src/arena.c \
	src/ast.c \
	src/parser.c \
	src/compiler.c \
	src/vm.c \
	src/std_lib.c
CORE_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(CORE_SRCS))

TEST_BINS := \
	$(BUILD_DIR)/test_core \
	$(BUILD_DIR)/test_vm \
	$(BUILD_DIR)/test_lang \
	$(BUILD_DIR)/test_tables \
	$(BUILD_DIR)/test_scripts \
	$(BUILD_DIR)/test_gc \
	$(BUILD_DIR)/test_modules

.PHONY: all debug release test test-stress-gc test-asan clean

all: debug

debug: CFLAGS += -g -O0
debug: $(CORE_OBJS)

release: CFLAGS += -O2 -DNDEBUG
release: $(CORE_OBJS)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

test: CFLAGS += -g -O0
test: $(TEST_BINS)
	@for t in $(TEST_BINS); do ./$$t || exit 1; done

test-stress-gc: CFLAGS += -g -O1 -DJUST_DEBUG_STRESS_GC
test-stress-gc: clean $(TEST_BINS)
	@for t in $(TEST_BINS); do ./$$t || exit 1; done

test-asan: CFLAGS += -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
test-asan: LDFLAGS += -fsanitize=address,undefined
test-asan: clean $(TEST_BINS)
	@for t in $(TEST_BINS); do ./$$t || exit 1; done

$(BUILD_DIR)/test_%: $(CORE_OBJS) tests/test_%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(CORE_OBJS) tests/test_$*.c -o $@ $(LDFLAGS)

clean:
	rm -rf $(BUILD_DIR)
