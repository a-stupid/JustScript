# JustScript

> **Just script. No types.**

**JustScript** คือภาษาสคริปต์แบบไม่มี static type (No Type Script) ที่ออกแบบให้มี **Table + Metatable แบบ Lua ตั้งแต่ต้น**, **Stack-based Bytecode VM**, **Tracing Garbage Collector** และ **Coroutine Library** เขียนตัว runtime ด้วยภาษา **C**

## เอกสาร (Obsidian Vault)

เอกสารการออกแบบทั้งหมดอยู่ในโฟลเดอร์ [`docs/`](docs/Home.md) โดยจัดรูปแบบสำหรับเปิดอ่านใน **Obsidian** (รองรับ YAML Frontmatter, `[[Wikilinks]]`, Callouts และ Mermaid Diagrams)

- [Home (Map of Content)](docs/Home.md)
- [01 — Language Syntax](docs/01-Language-Syntax.md)
- [02 — Modifiers and Scoping](docs/02-Modifiers-and-Scoping.md)
- [03 — Tables and Metatables](docs/03-Tables-and-Metatables.md)
- [04 — Coroutine Library](docs/04-Coroutine-Library.md)
- [05 — VM Architecture](docs/05-VM-Architecture.md)
- [06 — Tracing GC](docs/06-Tracing-GC.md)
- [07 — Module System and Require](docs/07-Module-System-and-Require.md)
- [08 — Task Library](docs/08-Task-Library.md)
- [09 — Development Roadmap](docs/09-Roadmap.md)
- [10 — Static Analyzer & LSP (`just-ls`)](docs/10-Analyzer-and-LSP.md)
- [11 — Modern Syntax & Ergonomics (v1.1)](docs/11-Modern-Syntax-and-Ergonomics.md)
- [12 — Standard Library & Primitive Methods](docs/12-Standard-Library-and-Primitive-Methods.md)
- [13 — Runtime Debugging, Advanced Metatables & VM Optimization](docs/13-Runtime-Debugging-and-Optimization.md)
- [14 — Embedding C API & Sandbox Safety](docs/14-Embedding-and-Sandbox-Safety.md)

## Quick Install (Copy & Paste — ไม่ต้อง clone repo)

**macOS / Linux / MSYS2 / WSL:**
```bash
curl -fsSL https://raw.githubusercontent.com/a-stupid/JustScript/main/scripts/install.sh | sh
```

ติดตั้งพร้อม **VS Code Extension (`.vsix`)** ในคำสั่งเดียว:
```bash
curl -fsSL https://raw.githubusercontent.com/a-stupid/JustScript/main/scripts/install.sh | sh -s -- --with-vsix
```

ถอนการติดตั้ง:
```bash
curl -fsSL https://raw.githubusercontent.com/a-stupid/JustScript/main/scripts/install.sh | sh -s -- --uninstall
```

## Build from Source, Native Packages & VS Code Extension

```bash
# Build & run all test suites
make test

# Install `just`, `just-ls`, `libjustscript.a`, `justscript.h`, `justscript.pc`
make install            # Linux: /usr/local | macOS Apple Silicon: /opt/homebrew | macOS Intel: /usr/local
make install PREFIX=~/.local   # User-local install (no sudo)

# Build VS Code extension (.vsix) into dist/
make vsix               # -> dist/justscript-0.1.0.vsix
make install-vsix       # or: code --install-extension dist/justscript-0.1.0.vsix

# Build OS native installers into dist/
make deb                # Linux (Debian/Ubuntu) -> dist/justscript_0.1.0_amd64.deb
make pkg                # macOS (.pkg installer) -> dist/justscript-0.1.0-macos-arm64.pkg

# Uninstall / Clean
make uninstall
make clean              # removes build/ (keeps dist/)
make distclean          # removes build/ and dist/
```
