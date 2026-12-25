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
