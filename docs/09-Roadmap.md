---
title: 09 — Development Roadmap
aliases:
  - Roadmap
  - Development Roadmap
tags:
  - justscript
  - roadmap
  - milestones
created: 2026-12-25
status: active
---

# 09 — Development Roadmap

หน้าหลัก: [[Home]]

> [!abstract] แผนการพัฒนา JustScript (ภาษา C)
> แบ่งการพัฒนาออกเป็น **8 Milestones** เรียงลำดับตาม dependency เพื่อให้ทุกขั้นสามารถคอมไพล์ รัน และเทสต์ได้จริงตั้งแต่ต้นจนจบ โดยวางโครงสร้าง `Table + Metatable`, `ObjThread` และ `GC Header` ไว้ตั้งแต่ Milestone แรกเพื่อไม่ต้องรื้อโค้ดภายหลัง

---

## ภาพรวมลำดับการพัฒนา

```mermaid
flowchart TD
    M0["M0: Language Spec & Obsidian Docs ✅"] --> M1["M1: Core Runtime Foundation (C)"]
    M1 --> M2["M2: Lexer, Bytecode & Stack VM"]
    M2 --> M3["M3: Modifiers, Control Flow & Closures"]
    M3 --> M4["M4: Tables, Metatables & type/typeof"]
    M4 --> M5["M5: Tracing GC (Tri-color Mark-Sweep)"]
    M5 --> M6["M6: pcall/xpcall & Module System (require)"]
    M5 --> M7["M7: std/coroutine & std/task"]
    M6 --> M8["M8: CLI, REPL & End-to-End Tests"]
    M7 --> M8
```

---

## Milestone 0 — Language Spec & Obsidian Docs (เสร็จแล้ว)
- [x] กำหนดไวยากรณ์หลัก `{ }`, ไม่มี `let`, bitwise 64-bit, compound assignment, `match`, `pcall`/`xpcall` ([[01-Language-Syntax]])
- [x] กำหนด 4 Modifiers: `public`, `local`, `const`, `readonly` ([[02-Modifiers-and-Scoping]])
- [x] ออกแบบ Table + First-class Metatable + `type()`/`typeof()`/`__type` ([[03-Tables-and-Metatables]])
- [x] ออกแบบ `std/coroutine` และ `std/task` ([[04-Coroutine-Library]], [[08-Task-Library]])
- [x] ออกแบบระบบ `require` (`std/`, `self/` สำหรับ `init.jus`, `./`, `../`, และ bare package name `"json"`) ([[07-Module-System-and-Require]])
- [x] ออกแบบ Stack-based VM และ Tri-color Tracing GC ([[05-VM-Architecture]], [[06-Tracing-GC]])

---

## Milestone 1 — Core Runtime Foundation (C23 + Makefile) ✅
> [!info] เป้าหมาย
> วางโครงสร้างโปรเจกต์ C และโครงสร้างข้อมูลพื้นฐานที่พร้อมสำหรับ Metatable และ Tracing GC ตั้งแต่วันแรก

- [x] สร้าง `Makefile` (รองรับ `debug`, `release`, `test`, `test-asan`, `stress-gc`)
- [x] `src/common.h` — มาโคร, integer types, C23 typed enums
- [x] `src/memory.h/.c` — ฟังก์ชัน `reallocate()` กลางสำหรับติดตาม `bytes_allocated`
- [x] `src/value.h/.c` — Tagged Union (`nil`, `bool`, `number`, `obj`) + `ValueArray`
- [x] `src/table.h/.c` — Open-addressing Hash Table (รองรับทุก `Value` เป็น key)
- [x] `src/object.h/.c` — `Obj` header, `ObjString` (FNV-1a interning), `ObjTable` (มี `metatable` pointer + `is_readonly`)
- [x] **Done when:** คอมไพล์ผ่านแบบ `-Wall -Wextra -Werror` และผ่าน C unit test ของ String interning + Hash Table

---

## Milestone 2 — Lexer, AST, Bytecode Chunk & Stack VM ✅
> [!info] เป้าหมาย
> สร้าง pipeline `Lexer -> Parser (AST + Arena) -> Bytecode Compiler -> Stack VM` ที่คอมไพล์นิพจน์และรัน bytecode ได้จริง

- [x] `src/chunk.h/.c` — `Chunk`, line tracking, bytecode disassembler (ช่วย debug)
- [x] `src/lexer.h/.c` — Tokenizer ครบทุก token (รองรับ optional `;`, comments, bitwise, compound ops, keywords)
- [x] `src/arena.h/.c` — Arena Allocator สำหรับ AST (จองเร็ว + free ทิ้งทั้งก้อน)
- [x] `src/ast.h/.c` & `src/parser.h/.c` — AST nodes, AST dumper และ Parser สำหรับ expressions (arithmetic, 64-bit bitwise, comparison, logical `&&`/`||`, ternary `? :`, `..`)
- [x] `src/compiler.h/.c` — เดิน AST แล้วปล่อย Bytecode ลง `Chunk`
- [x] `src/vm.h/.c` — `ObjThread` + Stack VM dispatch loop
- [x] **Done when:** รัน expression คำนวณเลข, bitwise 64-bit, ternary, logical short-circuit และต่อสตริงได้ถูกต้องพร้อม `bytes_allocated == 0` หลัง free

---

## Milestone 3 — Modifiers, Control Flow & Functions ✅
> [!info] เป้าหมาย
> เขียนโปรแกรมจริงที่มีตัวแปร, ลูป, `match`, และฟังก์ชัน closure ได้ครบ

- [x] Assignment แบบไม่มี `let` + 4 Modifiers: `public`, `local`, `const`, `readonly`
- [x] Compound assignment (`+=`, `-=`, `*=`, `/=`, `%=`, `..=`, `&=`, `|=`, `^=`, `<<=`, `>>=`)
- [x] Control flow: `if / else if / else`, `match`, `while`, `do ... while`, `for`, `for ... in`, `break`, `continue`
- [x] `function` declarations & anonymous functions, lexical closures (`ObjClosure`, `ObjUpvalue`), multiple return values
- [x] **Done when:** รัน Fibonacci (recursion), closure counter, `match` expression และทดสอบ `const` error ผ่านทั้งหมด

---

## Milestone 4 — Tables, Metatables & Introspection ✅
> [!info] เป้าหมาย
> ระบบ `Table + Metatable` ทำงานได้ครบตาม [[03-Tables-and-Metatables]]

- [x] Table literals `{ k: v }`, `[a, b, c]`, property access `t.k` / `t[k]`
- [x] Enforcement ของ `readonly` บน `OP_SET_TABLE` และ `rawset`
- [x] Built-ins: `setmetatable`, `getmetatable`, `rawget`, `rawset`, `rawequal`, `pairs`, `ipairs`, `tostring`
- [x] `type(v)` และ `typeof(v)` + `__type` (ทั้ง `string` และ `function`)
- [x] Metamethod dispatch ครบชุด (`__index`, `__newindex`, `__add`..`__shr`, `__eq`, `__lt`, `__le`, `__call`, `__tostring`, `__len`) + `MAX_METATABLE_DEPTH`
- [x] **Done when:** โค้ดตัวอย่าง `Vec(x, y)` ที่มี `__type`, `__add`, `__tostring`, `__index` รันได้ตรงตามเอกสาร 100%

---

## Milestone 5 — Tracing GC (Tri-color Mark-and-Sweep) ✅
> [!info] เป้าหมาย
> ระบบเก็บขยะทำงานอัตโนมัติ ไม่ leak และไม่ free object ที่ยังใช้งานอยู่ ([[06-Tracing-GC]])

- [x] `gray_stack` + `mark_object()` / `mark_value()` / `blacken_object()`
- [x] Mark `ObjTable->metatable` และ `entries` ทั้งหมด
- [x] Mark roots: `ObjThread` stacks, call frames, open upvalues, module globals/exports, pre-interned names, temp roots
- [x] Weak reference cleanup สำหรับ `vm.strings` interning pool (`table_remove_white`)
- [x] Sweep phase + dynamic threshold (`GC_HEAP_GROW_FACTOR = 2`)
- [x] รองรับ `__gc` finalizer + built-in `collectgarbage()`
- [x] **Done when:** ผ่าน test suite ทั้งหมดภายใต้ `JUST_DEBUG_STRESS_GC` (20,000+ รอบ GC) โดยไม่มี crash หรือ memory leak (`bytes_allocated == 0`)

---

## Milestone 6 — Error Handling & Module System (`require`) ✅
> [!info] เป้าหมาย
> จัดการ error แบบ `pcall`/`xpcall` และแยกโค้ดหลายไฟล์ด้วย `require` ได้ ([[07-Module-System-and-Require]])

- [x] `error(msg)`, `pcall(fn, ...)`, `xpcall(fn, handler, ...)`
- [x] `require()` path resolver: `std/...`, `self/...` (เฉพาะโฟลเดอร์ที่มี `init.jus`), relative `./` และ `../`, และ bare package name (เช่น `require("json")`)
- [x] `public` auto-export table + explicit top-level `return` fallback + per-module private isolation
- [x] Module cache (`vm.modules` + เพิ่มใน GC roots) และ circular require detection
- [x] Built-in `std/math`, `std/string`, `std/table`, `std/io`, `std/os`
- [x] **Done when:** โหลดข้ามไฟล์ด้วย `require("./vec")`, `require("self/core")`, `require("mini_json")` และ `require("std/math")` พร้อมจับ error ด้วย `pcall`/`xpcall` ผ่านทั้งโหมดปกติและ `STRESS_GC`

---

## Milestone 7 — `std/coroutine` & `std/task` ✅
> [!info] เป้าหมาย
> รองรับ cooperative concurrency เต็มรูปแบบ ([[04-Coroutine-Library]], [[08-Task-Library]])

- [x] `std/coroutine`: `create`, `resume`, `yield`, `status`, `running`, `wrap`
- [x] Stackful thread switching บน `ObjThread` + trace ทุก coroutine ที่เข้าถึงได้ใน GC
- [x] `std/task`: `spawn`, `defer`, `wait`, `delay`, `cancel`
- [x] VM Event Loop (Ready Queue + Timer Queue + เพิ่มใน GC roots)
- [x] **Done when:** รัน generator ด้วย `coroutine`, รัน concurrent workers ด้วย `task.spawn` / `task.wait` / `task.delay` / `task.cancel` ผ่านทั้งหมด

---

## Milestone 8 — CLI, REPL & Polish ✅
> [!info] เป้าหมาย
> ใช้งานจริงได้สะดวกจาก terminal พร้อมชุดเทสต์ครบทุกฟีเจอร์

- [x] CLI runner: `just <file.jus>`, `-e`, `--root`, `--ast`, `--disasm`, `--gc-stats`
- [x] Interactive REPL (รองรับ multi-line `{ }`, auto-print นิพจน์ และคำสั่ง `.help`/`.gc`/`.disasm`/`.ast`/`.exit`)
- [x] End-to-end test suite ใน `tests/scripts/*.jus` และ `tests/test_*.c`
- [x] จัดโครงสร้าง `src/` แบบ modular (`common`, `ast`, `bytecode`, `compiler`, `vm`, `require`, `stdlib`, `cli`) + Benchmark suite (`make bench`)

---

## Milestone 9 — Modern Syntax & Ergonomics (v1.1) ✅
> [!info] เป้าหมาย
> เติมไวยากรณ์ที่ทำให้เขียนสคริปต์จริงได้คล่องมือตาม [[11-Modern-Syntax-and-Ergonomics]]

- [x] Built-in `tonumber(v [, base])`
- [x] Variadic / Rest parameters (`function f(a, ...args)`) และ Spread (`...arr`, `...tbl`)
- [x] `enum` (auto-increment & 64-bit bitflags → `const readonly` table พร้อม `__type = "Enum"`)
- [x] Function Overloads อัตโนมัติ (ไม่ต้องมี keyword — แยกตามจำนวนพารามิเตอร์แบบ O(1) arity-only + variadic fallback)
- [x] String Interpolation (`` `Hello ${name}` ``), Optional Chaining (`?.`), Nullish Coalescing (`??`) และ Short Lambda (`(x) => expr`)

---

## Milestone 10 — Expanded Standard Library & Primitive Methods ✅
> [!info] เป้าหมาย
> ขยาย `std/*` ให้พร้อมใช้งานจริงและรองรับ Primitive Methods ตาม [[12-Standard-Library-and-Primitive-Methods]]

- [x] Primitive Methods: shared readonly metatables สำหรับ `string` (`"hi":upper()`) และ `number` (`(-5):abs()`)
- [x] ขยาย `std/string` (`split`, `replace`, `find`, `repeat`, `reverse`, `byte`, `char`, `format`)
- [x] ขยาย `std/table` (`sort`, `find`, `concat`, `clear`, `values`, `freeze`, `isfrozen`, `pack`, `unpack`)
- [x] ขยาย `std/math` (`random`, `randomseed`, `lerp`, `sign`, `tan`, `atan2`, `log`, `exp`, `deg`, `rad`, `HUGE`, `E`)
- [x] เพิ่ม `std/json` (`encode`, `decode`) และขยาย `std/os` (`args`, `time`, `date`, `exit`, `platform`) + `std/io` (`read_line`, `append_file`, `remove`, `list_dir`)

---

## Milestone 11 — Runtime Debugging & Advanced Metatables ✅
> [!info] เป้าหมาย
> Debug สคริปต์หลายไฟล์ได้ง่ายและครบชุด metatable ตาม [[13-Runtime-Debugging-and-Optimization]]

- [x] Full Stack Trace พร้อมชื่อไฟล์ ชื่อฟังก์ชัน และเลขบรรทัดเมื่อเกิด runtime error
- [x] `std/debug` (`traceback`, `info`, `getmetatable`, `memory`)
- [x] Advanced Metatables: `__unm`, `__iter`, `__metatable` lock
- [x] Weak Tables (`__mode = "k" | "v" | "kv"`) ใน Tracing GC

---

## Milestone 12 — Embedding C API & Sandbox Safety ✅
> [!info] เป้าหมาย
> Embed JustScript ลงในเกม, แอป หรือเซิร์ฟเวอร์ได้อย่างง่ายดายและปลอดภัยตาม [[14-Embedding-and-Sandbox-Safety]]

- [x] Public `include/justscript.h` Value/Handle API (`just_open`, `just_eval`, `just_call`, `just_call_method`, `just_bind`, `just_ref`/`just_unref`)
- [x] `JustUserdata` + `just_register_type()` (declaratively bind C/C++ objects + GC destructors)
- [x] Capability Sandbox (`just_config_sandbox()`, path-traversal jail, `on_require`/`on_print` hooks, `readonly_builtins`)
- [x] Execution Safety: `max_instructions`, `timeout_seconds`, `just_interrupt()`, `max_memory_bytes`, string/table/scheduler bomb guards, zero `exit()` + uncatchable `OOM`/`TIMEOUT`

---

## Milestone 13 — VM Performance Optimization & Tooling ✅
> [!info] เป้าหมาย
> ยกระดับความเร็ว VM ให้เทียบชั้น/แซง Lua 5.1.5 พร้อมเครื่องมือพัฒนา ([[13-Runtime-Debugging-and-Optimization]], [[10-Analyzer-and-LSP]])

- [x] Fused `OP_FORPREP` + `OP_FORLOOP` (เร่ง numeric `for` loop ~7.9x)
- [x] Hybrid Array + Hash Table ใน `JustObjTable` (เร่ง integer-indexed tables ~9.4x)
- [x] Pre-interned Metamethod Keys (`vm->mm_keys[]`) + Computed-goto dispatch + register-cached `ip`/`slots`
- [x] 64-bit NaN-boxing สำหรับ `JustValue` (16B → 8B)
- [x] Static Analyzer (`just check`) และ LSP Server (`just-ls` over JSON-RPC stdio)

---

## Milestone 14 — Smart Hybrid 5-Layer Analyzer & LSP (v2) ✅
> [!info] เป้าหมาย
> ยกระดับ `just check` และ `just-ls` ให้ "รู้ทุกอย่างโดยไม่ต้องเขียน Type" ด้วยสถาปัตยกรรม Hybrid 5 ชั้นตาม [[10-Analyzer-and-LSP]]

- [x] **Phase A — Error-Tolerant Parsing & Exact Byte Spans:** recovery เมื่อพิมพ์ค้าง (`a.b.`, `v:`) ให้ได้ `EXPR_INCOMPLETE_MEMBER` / `EXPR_ERROR` และวิเคราะห์บรรทัดถัดไปต่อได้
- [x] **Phase B — Recursive `JustShape` Graph:** Arena ของ `JustShapeId` รองรับ nested tables ลึกไม่จำกัด, `array_elem`, `SHAPE_UNION`, metatable `__index` inheritance chain และ `self` injection
- [x] **Phase C — Interprocedural Inference, CFG Narrowing & Stdlib Stubs:** สรุป `return_shape` ข้ามฟังก์ชัน, `SHAPE_PARAM_REF` call-site instantiation, `if (x != nil)` narrowing และ built-in stubs สำหรับ `std/*` + primitive methods
- [x] **Phase D — Cross-File Module Graph & Incremental Cache:** โหลด export shapes ข้ามไฟล์ผ่าน `require()`, `exports_hash` fingerprint, และ cross-file Go-to-Definition
- [x] **Phase E — Editor Integration & Packaging:** Tree-sitter grammar (`editors/tree-sitter-justscript/`), VS Code extension (`editors/vscode-justscript/`), `make vsix`, และ cross-OS `make install` / `make uninstall` (Linux, macOS, Windows MSYS2)
