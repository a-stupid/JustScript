---
title: 10 — Static Analyzer & LSP (just-ls)
aliases:
  - Static Analyzer
  - LSP
  - just-ls
tags:
  - justscript
  - analyzer
  - lsp
  - tooling
created: 2026-12-25
status: draft
---

# 10 — Static Analyzer & LSP (`just-ls`)

ย้อนกลับ: [[09-Roadmap]] | หน้าหลัก: [[Home]]

> [!abstract] เป้าหมาย
> แม้ JustScript จะเป็นภาษาที่ **ไม่มี static type** (No Type Script) แต่เราออกแบบ frontend ให้ใช้ **AST + Arena** ([[05-VM-Architecture]]) ตั้งแต่ต้น เพื่อให้สามารถสร้าง **Static Analyzer (`just check`)** และ **Language Server (`just-ls`)** ที่ฉลาดระดับ `lua-language-server` / `luau-lsp` ได้โดยแชร์โค้ด Lexer + Parser ชุดเดียวกับตัว VM

---

## 1. สถาปัตยกรรมภาพรวม (Shared Frontend)

```mermaid
flowchart LR
    SRC["Source (.jus)"] --> LEX["Shared C23 Lexer<br/>(line, col, byte span)"]
    LEX --> PARSE["Shared C23 Parser<br/>(Error-Tolerant Mode)"]
    PARSE --> AST["AST in Arena"]
    AST --> VM["Bytecode Compiler -> Stack VM<br/>(just run)"]
    AST --> ANA["Static Analyzer<br/>(Symbol Table + Shape Inference)"]
    ANA --> CLI["CLI Checker<br/>(just check)"]
    ANA --> LSP["LSP Server (JSON-RPC)<br/>(just-ls)"]
    LSP --> ED["VS Code / Neovim / Zed / Cursor"]
```

> [!tip] ข้อดีของการแชร์ Frontend เดียวกัน
> ไม่มีปัญหา syntax ของ Editor ไม่ตรงกับตัวรัน VM — แก้ grammar ที่เดียวได้ทั้ง `just` และ `just-ls`

---

## 2. 4 แกนหลักของ Analyzer ที่ฉลาด

### 2.1 Error-Tolerant Parser + Byte Spans
- เวลาผู้ใช้พิมพ์โค้ดค้างอยู่ เช่น `vec.` โค้ดยังเป็น syntax error อยู่
- Parser ในโหมด Analyzer จะ **ไม่หยุดทันที** แต่จะสร้าง placeholder node (เช่น `EXPR_ERROR`) แล้ว parse บรรทัดถัดไปต่อ
- ทุก AST node เก็บตำแหน่ง `start_offset .. end_offset` (byte span) เพื่อ map กับตำแหน่ง cursor ใน editor ได้แม่นยำ

### 2.2 Cross-file Symbol Table & Module Graph
- เก็บข้อมูลทุกตัวแปรและฟังก์ชัน: ตำแหน่งประกาศ, modifiers (`public`, `local`, `const`, `readonly`), และจุดที่ถูกอ้างอิงทั้งหมด
- เชื่อมโยงตามกฎ `require()` จาก [[07-Module-System-and-Require]]:
  - `require("std/...")` -> ดึง signature ของ built-in stdlib
  - `require("self/...")` -> ตามไปอ่าน `<root>/<path>/init.jus`
  - `require("./...")` / `require("../...")` -> ตามไฟล์ relative
  - `require("json")` -> ตามแพ็กเกจในโฟลเดอร์ packages
- ตรวจจับ error ตั้งแต่ก่อนรัน (Diagnostics):
  - Assign ทับตัวแปร `const`
  - แก้ field ของ table ที่ประกาศ `readonly`
  - เรียกใช้ตัวแปรที่ไม่ได้ประกาศ หรือตัวแปรที่ไม่ได้ใช้ (unused variable warning)
  - ผสม modifier ผิดกฎ (เช่น `public local`)
  - `require` หาไฟล์ไม่เจอ หรือ `self/...` ไม่มี `init.jus`

### 2.3 Table & Metatable Shape Inference *(หัวใจของภาษาไม่มี Type)*
แม้ไม่มี type annotation แต่ Analyzer จะ **เดาโครงสร้าง (Shape)** ของค่าแต่ละตัวแบบ flow-sensitive:

```js
vec_mt = {}
vec_mt.__type = "Vec2"
vec_mt.__index = vec_mt
vec_mt.length_sq = function(self) {
    return self.x * self.x + self.y * self.y
}

v = setmetatable({ x: 3, y: 4 }, vec_mt)
v. // <-- Analyzer แนะนำ: x, y (จาก table) + length_sq (จาก vec_mt.__index)
   //     Hover ที่ v แสดง: Vec2 { x: number, y: number }
```

- **Table Shape:** จำ key ที่ถูกสร้างใน `{ x: 3, y: 4 }` และการ assign `t.foo = ...`
- **Metatable Tracking:** เมื่อเห็น `setmetatable(t, mt)` จะผูก shape ของ `t` เข้ากับ `mt.__index` และชื่อ `__type` ([[03-Tables-and-Metatables]])
- **Control-Flow Narrowing:** เช่นใน `if (x != nil) { ... }` จะรู้ว่า `x` ไม่ใช่ `nil`

### 2.4 Incremental Analysis Cache
- เก็บ AST และ `public` export summary ของแต่ละไฟล์ไว้ใน cache
- เมื่อแก้ 1 ไฟล์ จะ re-parse และ re-analyze เฉพาะไฟล์นั้น + ไฟล์ที่ `require` มัน (ไม่สแกนทั้งโปรเจกต์ใหม่ทุก keystroke)

---

## 3. ฟีเจอร์ของ `just-ls` (LSP Capabilities)

| ฟีเจอร์ | การทำงานใน JustScript |
|---|---|
| **Diagnostics** | ขีดเส้นแดง/เหลืองทันที (`const`, `readonly`, syntax, unresolved `require`, unused var) |
| **Autocomplete** | เติมตัวแปรใน scope, `public` exports ข้ามไฟล์, fields ของ `table` และ methods จาก `metatable.__index` |
| **Hover** | แสดง `typeof` (`__type`), โครงสร้าง fields ของ table และ modifiers (`public const readonly`) |
| **Go to Definition** | กดข้ามไฟล์ผ่าน `require("./vec")` / `require("self/core")` ไปยังจุดประกาศได้ทันที |
| **Find References / Rename** | หาจุดใช้งานทั้งหมดและ rename ตัวแปร/ฟังก์ชันได้อย่างปลอดภัยตาม lexical scope |

---

## 4. ลำดับการพัฒนา Tooling

1. **Tree-sitter Grammar (`tree-sitter-justscript`):** สำหรับ Syntax Highlighting ที่แม่นยำใน Neovim, Zed, VS Code และ GitHub
2. **CLI Static Analyzer (`just check`):** ตรวจโค้ดทั้งโปรเจกต์จาก terminal (เหมาะใช้ใน CI)
3. **LSP Server (`just-ls`):** ครอบ Analyzer ด้วย JSON-RPC over stdio + VS Code extension เปลือกบางๆ
