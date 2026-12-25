---
title: JustScript — Home (MOC)
aliases:
  - JustScript Home
  - JustScript MOC
tags:
  - justscript
  - moc
  - spec
created: 2026-12-25
status: draft
---

# JustScript Documentation

> [!abstract] ปรัชญาของภาษา
> **JustScript — Just script. No types.**
> ภาษาสคริปต์ที่ตัดความซับซ้อนของระบบ type และ `class` ทิ้งทั้งหมด เหลือเพียงโครงสร้างที่เล็ก ชัดเจน และต่อยอดได้ไม่จำกัดด้วย **Table + Metatable แบบ Lua** ทำงานบน **Stack-based Bytecode VM** พร้อม **Tracing GC** ที่เขียนด้วยภาษา **C**

---

## Map of Content (สารบัญเอกสาร)

### 1. การออกแบบภาษา (Language Design)
- [[01-Language-Syntax]] — ไวยากรณ์หลัก `{ }`, ไม่มี `let`, optional `;`, `function`, operators, control flow
- [[02-Modifiers-and-Scoping]] — กฎของ 4 Modifiers (`public`, `local`, `const`, `readonly`) และระบบ Module Scope
- [[03-Tables-and-Metatables]] — โครงสร้าง `Table` และระบบ `Metatable` แบบ Lua ตั้งแต่ Day 1
- [[04-Coroutine-Library]] — ไลบรารีมาตรฐาน `coroutine` สำหรับการทำงานแบบ cooperative concurrency
- [[07-Module-System-and-Require]] — ระบบโมดูล `require` (`std/`, `self/` สำหรับ `init.jus`, `./`, `../`, และชื่อแพ็กเกจตรงๆ)
- [[08-Task-Library]] — ไลบรารีมาตรฐาน `std/task` (Cooperative Scheduler คู่กับ `coroutine`)

### 2. สถาปัตยกรรมภายในและเครื่องมือ (Runtime & Tooling)
- [[05-VM-Architecture]] — โครงสร้าง Stack-based VM, Bytecode, Value representation, Closures และ Upvalues
- [[06-Tracing-GC]] — ระบบ Tri-color Mark-and-Sweep Tracing Garbage Collector ในภาษา C
- [[09-Roadmap]] — แผนการพัฒนาแบบละเอียด (Milestone 0–8)
- [[10-Analyzer-and-LSP]] — สถาปัตยกรรม Static Analyzer (`just check`) และ LSP Server (`just-ls`)

---

## ภาพรวมจุดเด่นของ JustScript

| หัวข้อ | การตัดสินใจออกแบบ |
|---|---|
| **Type System** | ไม่มี Static Type / Type Annotation (Dynamic Runtime Values) |
| **Syntax Style** | C-like `{ }`, ไม่บังคับ `;`, ไม่มี keyword `let` |
| **Modifiers** | มีแค่ 4 ตัว: `public`, `local`, `const`, `readonly` |
| **Visibility** | Private by default (ใน module เดียวกันมองเห็นกันหมด, `public` เพื่อ export) |
| **Data Structure** | `Table` เป็นโครงสร้างข้อมูลหลัก (Array + Map + Object) |
| **Extensibility** | First-class **Metatable** แบบ Lua ตั้งแต่ต้น |
| **Concurrency** | Built-in **`coroutine` library** (Stackful, Asymmetric) |
| **Implementation** | ภาษา **C**, Stack-based VM + Tracing GC |
| **File Extension** | `.jus` |

---

## Roadmap การพัฒนา

ดูแผนงานแบบละเอียดพร้อม checklist แต่ละขั้นได้ที่ [[09-Roadmap]]

```mermaid
flowchart LR
    M1["Milestone 1<br/>Value, Obj, String, Table"] --> M2["Milestone 2<br/>Lexer, Compiler, Stack VM"]
    M2 --> M3["Milestone 3<br/>Metatables & readonly"]
    M3 --> M4["Milestone 4<br/>Tracing GC"]
    M4 --> M5["Milestone 5<br/>Coroutine Library & Modules"]
    M5 --> M6["Milestone 6<br/>REPL & CLI (.jus)"]
```

> [!tip] วิธีใช้งานเอกสารนี้ใน Obsidian
> เปิดโฟลเดอร์ `docs/` เป็น Vault ใน Obsidian เพื่อใช้งาน Graph View, Backlinks และ Mermaid diagrams ได้เต็มรูปแบบ
