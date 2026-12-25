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

## Milestone 7 — `std/coroutine` & `std/task`
> [!info] เป้าหมาย
> รองรับ cooperative concurrency เต็มรูปแบบ ([[04-Coroutine-Library]], [[08-Task-Library]])

- [ ] `std/coroutine`: `create`, `resume`, `yield`, `status`, `running`, `wrap`
- [ ] Stackful thread switching บน `ObjThread` + trace ทุก coroutine ที่เข้าถึงได้ใน GC
- [ ] `std/task`: `spawn`, `defer`, `wait`, `delay`, `cancel`
- [ ] VM Event Loop (Ready Queue + Timer Queue + เพิ่มใน GC roots)
- [ ] **Done when:** รัน generator ด้วย `coroutine`, รัน concurrent workers ด้วย `task.spawn` / `task.wait` / `task.delay` / `task.cancel` ผ่านทั้งหมด

---

## Milestone 8 — CLI, REPL & Polish
> [!info] เป้าหมาย
> ใช้งานจริงได้สะดวกจาก terminal พร้อมชุดเทสต์ครบทุกฟีเจอร์

- [ ] CLI runner: `just <file.jus>`, `--disasm`, `--gc-stats`
- [ ] Interactive REPL (รองรับ multi-line `{ }` และแสดงผลค่าที่ evaluate)
- [ ] End-to-end test suite ใน `tests/*.jus`
- [ ] **Future / Post-v1 Ideas:**
  - Static Analyzer (`just check`) + **LSP Server (`just-ls`)** พร้อม Error-Tolerant Parser, Table/Metatable Inference และ Tree-sitter grammar ([[10-Analyzer-and-LSP]])
  - อัปเกรด `Value` เป็น **64-bit NaN-boxing** เพื่อลดขนาด memory และเพิ่มความเร็ว
  - อัปเกรด Tracing GC เป็น **Incremental Tri-color GC** (ลด pause time)
  - สร้าง Package Manager สำหรับ bare package imports (เช่น `require("json")`)
