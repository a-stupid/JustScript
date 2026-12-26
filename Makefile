# ============================================================
# OS & Toolchain Auto-Detection (Linux / macOS / Windows MSYS2)
# ============================================================
UNAME_S := $(shell uname -s 2>/dev/null || echo Unknown)
UNAME_M := $(shell uname -m 2>/dev/null || echo unknown)

EXE :=
ifeq ($(UNAME_S),Darwin)
  HOST_OS := macos
  # Apple Silicon Homebrew uses /opt/homebrew; Intel Mac uses /usr/local
  ifneq ($(wildcard /opt/homebrew/bin),)
    PREFIX ?= /opt/homebrew
  else
    PREFIX ?= /usr/local
  endif
else ifneq (,$(findstring MINGW,$(UNAME_S))$(findstring MSYS,$(UNAME_S))$(findstring CYGWIN,$(UNAME_S)))
  HOST_OS := windows
  EXE     := .exe
  PREFIX  ?= $(HOME)/.local
else
  HOST_OS := linux
  PREFIX  ?= /usr/local
endif

DESTDIR    ?=
BINDIR     ?= $(PREFIX)/bin
LIBDIR     ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
PKGCFGDIR  ?= $(LIBDIR)/pkgconfig

VERSION := 0.1.0

ifeq ($(origin CC),default)
  CC := clang
endif
AR      ?= ar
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
DIST_DIR    := dist
JUST_BIN    := $(BUILD_DIR)/just$(EXE)
JUST_LS_BIN := $(BUILD_DIR)/just-ls$(EXE)
JUST_LIB    := $(BUILD_DIR)/libjustscript.a
VSIX_FILE   := $(DIST_DIR)/justscript-$(VERSION).vsix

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
	$(BUILD_DIR)/test_core$(EXE) \
	$(BUILD_DIR)/test_vm$(EXE) \
	$(BUILD_DIR)/test_lang$(EXE) \
	$(BUILD_DIR)/test_tables$(EXE) \
	$(BUILD_DIR)/test_scripts$(EXE) \
	$(BUILD_DIR)/test_gc$(EXE) \
	$(BUILD_DIR)/test_modules$(EXE) \
	$(BUILD_DIR)/test_concurrency$(EXE) \
	$(BUILD_DIR)/test_cli$(EXE) \
	$(BUILD_DIR)/test_embed$(EXE) \
	$(BUILD_DIR)/test_tooling$(EXE)

.PHONY: all debug release lib test test-stress-gc test-asan bench vsix install-vsix deb pkg install uninstall clean distclean

all: debug

debug: CFLAGS += -g -O0
debug: $(JUST_BIN) $(JUST_LS_BIN) $(JUST_LIB)

release: CFLAGS += -O2 -DNDEBUG
release: $(JUST_BIN) $(JUST_LS_BIN) $(JUST_LIB)

lib: release

bench: release
	python3 bench/run_bench.py

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(JUST_LIB): $(LIB_OBJS) | $(BUILD_DIR)
	$(AR) rcs $@ $^

$(JUST_BIN): $(LIB_OBJS) $(CLI_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(LIB_OBJS) $(CLI_OBJS) -o $@ $(LDFLAGS)

$(JUST_LS_BIN): $(LIB_OBJS) $(LSP_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(LIB_OBJS) $(LSP_OBJS) -o $@ $(LDFLAGS)

vsix:
	python3 scripts/build_vsix.py

install-vsix: vsix
	@if command -v code >/dev/null 2>&1; then \
		code --install-extension $(VSIX_FILE) --force; \
	else \
		echo "VS Code CLI 'code' not found on PATH."; \
		echo "Install manually via VS Code Extensions -> '...' -> Install from VSIX: $(VSIX_FILE)"; \
	fi

install: release
	@echo "Installing JustScript $(VERSION) for $(HOST_OS) ($(UNAME_M)) into $(DESTDIR)$(PREFIX)..."
	@mkdir -p "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(LIBDIR)" "$(DESTDIR)$(INCLUDEDIR)" "$(DESTDIR)$(PKGCFGDIR)"
	install -m 755 "$(JUST_BIN)" "$(DESTDIR)$(BINDIR)/just$(EXE)"
	install -m 755 "$(JUST_LS_BIN)" "$(DESTDIR)$(BINDIR)/just-ls$(EXE)"
	install -m 644 "$(JUST_LIB)" "$(DESTDIR)$(LIBDIR)/libjustscript.a"
	install -m 644 include/justscript.h "$(DESTDIR)$(INCLUDEDIR)/justscript.h"
	@{ \
		echo "prefix=$(PREFIX)"; \
		echo "exec_prefix=\$${prefix}"; \
		echo "libdir=\$${exec_prefix}/lib"; \
		echo "includedir=\$${prefix}/include"; \
		echo ""; \
		echo "Name: justscript"; \
		echo "Description: JustScript C23 embeddable scripting language VM & runtime"; \
		echo "Version: $(VERSION)"; \
		echo "Libs: -L\$${libdir} -ljustscript -lm"; \
		echo "Cflags: -I\$${includedir}"; \
	} > "$(DESTDIR)$(PKGCFGDIR)/justscript.pc"
	@chmod 644 "$(DESTDIR)$(PKGCFGDIR)/justscript.pc"
	@echo "[ok] Installed:"
	@echo "  $(DESTDIR)$(BINDIR)/just$(EXE)"
	@echo "  $(DESTDIR)$(BINDIR)/just-ls$(EXE)"
	@echo "  $(DESTDIR)$(LIBDIR)/libjustscript.a"
	@echo "  $(DESTDIR)$(INCLUDEDIR)/justscript.h"
	@echo "  $(DESTDIR)$(PKGCFGDIR)/justscript.pc"
	@case ":$$PATH:" in \
		*":$(BINDIR):"*) ;; \
		*) echo "Note: Add '$(BINDIR)' to your PATH (e.g. export PATH=\"$(BINDIR):\$$PATH\")" ;; \
	esac

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/just$(EXE)" \
	      "$(DESTDIR)$(BINDIR)/just-ls$(EXE)" \
	      "$(DESTDIR)$(LIBDIR)/libjustscript.a" \
	      "$(DESTDIR)$(INCLUDEDIR)/justscript.h" \
	      "$(DESTDIR)$(PKGCFGDIR)/justscript.pc"
	@echo "[ok] Uninstalled JustScript from $(DESTDIR)$(PREFIX)"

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

$(BUILD_DIR)/test_%$(EXE): $(LIB_OBJS) tests/test_%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(LIB_OBJS) tests/test_$*.c -o $@ $(LDFLAGS)

deb: release
	@mkdir -p $(DIST_DIR)
	@DEB_ARCH=$$(dpkg --print-architecture 2>/dev/null || echo amd64); \
	STAGE=$(BUILD_DIR)/deb_stage; \
	rm -rf "$$STAGE"; \
	$(MAKE) install DESTDIR="$$STAGE" PREFIX=/usr; \
	mkdir -p "$$STAGE/DEBIAN"; \
	{ \
		echo "Package: justscript"; \
		echo "Version: $(VERSION)"; \
		echo "Section: devel"; \
		echo "Priority: optional"; \
		echo "Architecture: $$DEB_ARCH"; \
		echo "Maintainer: JustScript <noreply@github.com>"; \
		echo "Description: JustScript C23 scripting language VM, CLI, LSP & C SDK"; \
	} > "$$STAGE/DEBIAN/control"; \
	dpkg-deb --build "$$STAGE" "$(DIST_DIR)/justscript_$(VERSION)_$$DEB_ARCH.deb"; \
	echo "[ok] Built Debian package: $(DIST_DIR)/justscript_$(VERSION)_$$DEB_ARCH.deb"

pkg: release
	@if [ "$(HOST_OS)" != "macos" ]; then \
		echo "Error: 'make pkg' requires macOS (pkgbuild)." >&2; \
		exit 1; \
	fi
	@mkdir -p $(DIST_DIR)
	@STAGE=$(BUILD_DIR)/pkg_stage; \
	rm -rf "$$STAGE"; \
	$(MAKE) install DESTDIR="$$STAGE" PREFIX=/usr/local; \
	pkgbuild \
		--root "$$STAGE" \
		--identifier "dev.justscript.pkg" \
		--version "$(VERSION)" \
		--install-location "/" \
		"$(DIST_DIR)/justscript-$(VERSION)-macos-$(UNAME_M).pkg"; \
	echo "[ok] Built macOS installer: $(DIST_DIR)/justscript-$(VERSION)-macos-$(UNAME_M).pkg"

clean:
	rm -rf $(BUILD_DIR)

distclean:
	rm -rf $(BUILD_DIR) $(DIST_DIR)
