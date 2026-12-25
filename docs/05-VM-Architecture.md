---
title: 05 — VM Architecture
aliases:
  - VM Architecture
  - Stack VM
  - Bytecode VM
tags:
  - justscript
  - vm
  - bytecode
  - c-runtime
created: 2026-12-25
status: draft
---

# 05 — VM Architecture

ย้อนกลับ: [[04-Coroutine-Library]] | หน้าหลัก: [[Home]] | ถัดไป: [[06-Tracing-GC]]

> [!abstract] ภาพรวม
> JustScript ใช้ **Stack-based Bytecode VM** เขียนด้วยภาษา **C23** โดยมี pipeline แบบ `Lexer -> Parser (AST + Arena) -> Bytecode Compiler -> Stack VM` เพื่อให้รองรับ syntax อย่าง `modifiers`, `match`, compound assignment และ multi-assignment ได้สะอาด อ่านง่าย และ debug ได้สะดวก

---

## 1. Execution Pipeline

```mermaid
flowchart LR
    SRC["Source Code (.jus)"] --> LEX["Lexer / Scanner<br/>(Tokens)"]
    LEX --> PARSE["Parser<br/>(AST in Arena)"]
    PARSE --> COMP["Bytecode Compiler<br/>(AST -> Bytecode)"]
    COMP --> CHUNK["Bytecode Chunk<br/>(Opcodes + Constants)"]
    CHUNK --> VM["Stack-based VM<br/>(Dispatch Loop)"]
    VM <--> GC["Tracing GC<br/>(Heap Objects)"]
```

> [!tip] ทำไมใช้ AST + Arena Allocator
> - **แยกหน้าที่ชัดเจน:** Parser จัดการ syntax (`public const readonly`, `match`, `a, b = f()`, `t[k] += 1`) ส่วน Compiler เดิน AST ปล่อย bytecode
> - **Arena Allocator:** จอง AST node เป็นก้อนเดียวแล้ว `free` ทิ้งทั้งก้อนทันทีหลังคอมไพล์เสร็จ เร็วและไม่มี memory leak
> - **Debug ง่าย:** สามารถสั่ง dump AST ดูได้ทันทีเมื่อต้องการเช็กว่าปัญหาอยู่ที่ Parser หรือ VM

---

## 2. Value Representation

เริ่มต้นด้วย **Tagged Union** (อ่านและ debug ง่ายใน C และสามารถอัปเกรดเป็น 64-bit NaN-boxing ภายหลังได้โดยไม่กระทบส่วนอื่น):

```c
typedef enum {
    VAL_NIL,
    VAL_BOOL,
    VAL_NUMBER,
    VAL_OBJ,     // ชี้ไปยัง heap object ที่ GC ดูแล
} ValueType;

typedef struct {
    ValueType type;
    union {
        bool boolean;
        double number;
        Obj* obj;
    } as;
} Value;
```

---

## 3. Heap Objects (`Obj` Hierarchy)

ทุก object ที่จัดสรรบน heap จะขึ้นต้นด้วย `Obj` header เหมือนกัน (struct inheritance ใน C) เพื่อให้ [[06-Tracing-GC]] จัดการได้แบบ uniform:

```c
typedef enum {
    OBJ_STRING,
    OBJ_TABLE,
    OBJ_FUNCTION,
    OBJ_CLOSURE,
    OBJ_UPVALUE,
    OBJ_NATIVE,
    OBJ_THREAD,   // สำหรับ [[04-Coroutine-Library]]
} ObjType;

typedef struct Obj {
    ObjType type;
    bool is_marked;
    struct Obj* next; // intrusive linked list ของทุก object บน heap
} Obj;
```

| ObjType | หน้าที่ |
|---|---|
| `OBJ_STRING` | สตริง immutable พร้อม cached FNV-1a hash (interned ใน string pool) |
| `OBJ_TABLE` | Hash table หลัก มี `metatable` pointer และ flag `is_readonly` ([[03-Tables-and-Metatables]]) |
| `OBJ_FUNCTION` | โค้ด bytecode (`Chunk`), จำนวน arity, จำนวน upvalues |
| `OBJ_CLOSURE` | หุ้ม `ObjFunction` + array ของ `ObjUpvalue*` สำหรับ lexical closure |
| `OBJ_UPVALUE` | เก็บตัวแปรที่ถูก capture ข้าม scope (open -> closed เมื่อหลุด stack) |
| `OBJ_NATIVE` | ฟังก์ชัน C ที่เปิดให้สคริปต์เรียก (เช่น `print`, `setmetatable`, `coroutine.*`) |
| `OBJ_THREAD` | Execution state ของ coroutine (stack + call frames + open upvalues) |

---

## 4. Core Bytecode Opcodes (ฉบับเริ่มต้น)

| กลุ่ม | Opcodes | การทำงาน |
|---|---|---|
| **Stack & Constants** | `OP_CONSTANT`, `OP_NIL`, `OP_TRUE`, `OP_FALSE`, `OP_POP` | วาง/เอาค่าออกจาก stack |
| **Variables** | `OP_GET_LOCAL`, `OP_SET_LOCAL`, `OP_GET_UPVALUE`, `OP_SET_UPVALUE`, `OP_GET_MODULE`, `OP_SET_MODULE`, `OP_EXPORT_PUBLIC` | จัดการตัวแปร (เช็ก `const` ที่ compile-time/slot flag) |
| **Tables & Metatables** | `OP_NEW_TABLE`, `OP_MAKE_READONLY`, `OP_GET_TABLE`, `OP_SET_TABLE` | สร้าง table, ล็อก `readonly`, อ่าน/เขียนพร้อมรองรับ `__index` / `__newindex` |
| **Operators** | `OP_ADD`, `OP_SUB`, `OP_MUL`, `OP_DIV`, `OP_MOD`, `OP_NEGATE`, `OP_NOT`, `OP_LEN`, `OP_EQUAL`, `OP_LESS`, `OP_LESS_EQUAL`, `OP_CONCAT` | คำนวณพื้นฐาน + fallback ไปเรียก metamethod ถ้า operand เป็น table ที่มี metatable |
| **Bitwise (64-bit)** | `OP_BAND`, `OP_BOR`, `OP_BXOR`, `OP_BNOT`, `OP_SHL`, `OP_SHR` | แปลงเป็น `int64_t` + fallback ไปเรียก `__band`..`__shr` |
| **Control Flow** | `OP_JUMP`, `OP_JUMP_IF_FALSE`, `OP_LOOP` | `if/else`, `match`, ternary `? :`, `while`, `do...while`, `for`, `for...in`, `break`, `continue` |
| **Functions & Closures** | `OP_CLOSURE`, `OP_CLOSE_UPVALUE`, `OP_CALL`, `OP_RETURN` | สร้าง closure, เรียกฟังก์ชันหรือ table ที่มี `__call`, multiple return, รองรับ `pcall`/`xpcall` |

---

## 5. CallFrame และโครงสร้าง VM

```c
typedef struct {
    ObjClosure* closure;
    uint8_t* ip;          // Instruction pointer ปัจจุบัน
    Value* slots;         // จุดเริ่มต้นของ local variables บน stack
} CallFrame;
```

> [!tip] ออกแบบให้พร้อมสำหรับ Coroutine ตั้งแต่ต้น
> แทนที่จะเก็บ `stack[]` และ `frames[]` ไว้ใน `VM` struct โดยตรง ให้เก็บไว้ใน `ObjThread` แล้วให้ `VM` ชี้ `vm.current_thread` ไปยัง thread ที่กำลังรันอยู่ วิธีนี้จะทำให้การเพิ่ม [[04-Coroutine-Library]] ในภายหลังไม่ต้องรื้อ VM ใหม่

---

## 6. โครงสร้างไฟล์ C ที่วางแผนไว้

```text
JustScript/
├── Makefile
├── docs/                  # Obsidian Vault (เอกสารนี้)
├── src/
│   ├── main.c             # CLI & REPL
│   ├── common.h           # Types, flags, debug macros
│   ├── memory.h / .c      # Allocator + Tracing GC
│   ├── value.h / .c       # Value & ValueArray
│   ├── object.h / .c      # ObjString, ObjTable, ObjFunction, ObjClosure, ObjThread
│   ├── table.h / .c       # Hash table (open addressing / linear probing)
│   ├── chunk.h / .c       # Bytecode chunk + disassembler
│   ├── lexer.h / .c       # Tokenizer
│   ├── arena.h / .c       # Arena allocator สำหรับ AST
│   ├── ast.h / .c         # AST node definitions + AST dumper
│   ├── parser.h / .c      # Recursive-descent + Pratt parser -> AST
│   ├── compiler.h / .c    # AST -> Bytecode compiler
│   ├── vm.h / .c          # Stack VM (ObjThread) + metamethod dispatch
│   └── stdlib.h / .c      # print, setmetatable, getmetatable, raw*, coroutine.*
└── tests/                 # ชุดเทสต์ไฟล์ .jus
```
