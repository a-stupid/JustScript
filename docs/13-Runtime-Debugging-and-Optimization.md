---
title: 13 — Runtime Debugging, Advanced Metatables & VM Optimization
aliases:
  - Runtime Debugging
  - Stack Trace
  - VM Optimization
  - Benchmarks
tags:
  - justscript
  - debug
  - stack-trace
  - metatable
  - performance
  - benchmark
created: 2026-12-25
status: draft
---

# 13 — Runtime Debugging, Advanced Metatables & VM Optimization

ย้อนกลับ: [[12-Standard-Library-and-Primitive-Methods]] | หน้าหลัก: [[Home]]

> [!abstract] 3 เสาหลักสู่ Runtime ระดับ Production
> 1. **Runtime Debugging & Stack Traces** — รู้จุดพังและสายการเรียกฟังก์ชันข้ามไฟล์ทันที
> 2. **Advanced Metatables & Weak Tables** — เติม metamethods ที่ขาดให้ครบ (`__unm`, `__iter`, `__metatable`, `__mode`)
> 3. **VM Performance Optimization** — แผนยกระดับความเร็วจากผล Benchmark จริงเทียบ Lua 5.1.5 และ Luau 0.751

---

## 1. Runtime Debugging & Stack Trace

### 1.1 Full Stack Trace บน Runtime Error
ทุก `JustObjFunction` จะเก็บ **`JustObjString* source_name`** (ชื่อไฟล์ เช่น `src/signal.jus` หรือ `<repl>`) เพื่อสร้าง stack trace ย้อนกลับทุก `JustCallFrame` บน `vm->current_thread` เมื่อเกิด runtime error:

```text
Runtime error: Attempt to index a nil value.
stack traceback:
    tests/signal.jus:31: in function 'Fire'
    tests/game.jus:18: in function 'on_hit'
    tests/main.jus:42: in <script>
```

- ทำงานร่วมกับ `xpcall(fn, handler)` โดย `handler` สามารถเรียก `debug.traceback(err)` เพื่อเก็บ stack trace ก่อน unwind ได้
- แสดงชื่อฟังก์ชันจาก `function Signal:Fire()` และ `function foo()` ได้ถูกต้อง (anonymous แสดงเป็น `<anonymous>`)

### 1.2 `std/debug` (`src/stdlib/std_debug.c`)

| ฟังก์ชัน | พารามิเตอร์ | คืนค่า | คำอธิบาย |
|---|---|---|---|
| `debug.traceback([msg, level])` | `string, number` | `string` | คืนสตริง stack trace ของ thread ปัจจุบันตั้งแต่ frame ระดับ `level` |
| `debug.info(level)` | `number` | `table \| nil` | คืน `{ name, source, line, arity }` ของ call frame ระดับนั้น |
| `debug.getmetatable(v)` | `any` | `table \| nil` | อ่าน metatable จริง (ข้ามการซ่อนของ `__metatable`) |
| `debug.memory()` | — | `table` | คืน `{ bytes_allocated, next_gc, collections, live_strings }` |

---

## 2. Advanced Metatables & Weak Tables

ส่วนขยายต่อจาก [[03-Tables-and-Metatables]] และ [[06-Tracing-GC]]:

### 2.1 Metamethods ที่เพิ่มเข้ามา
| Metamethod | การทำงาน | ตัวอย่าง |
|---|---|---|
| `__unm` | Unary minus (`-a`) | `-vec` คืน `Vec(-a.x, -a.y)` |
| `__iter` | กำหนด custom iterator สำหรับ `for k, v in obj { ... }` | ทำให้ `Obj` ใดๆ ใช้ใน generalized `for-in` ได้ตรงๆ แบบ Luau |
| `__metatable` | ป้องกันการอ่าน/แก้ไข metatable | `getmetatable(t)` คืนค่าของ `__metatable` แทน และ `setmetatable(t, ...)` จะ throw error |

### 2.2 Weak Tables (`__mode`)
รองรับ weak references ใน Tracing GC ([[06-Tracing-GC]]) เพื่อสร้าง Cache หรือ Event/Signal Listener ที่ไม่เกิด memory leak:

| ค่า `__mode` | พฤติกรรมใน GC |
|---|---|
| `"k"` | **Weak keys:** ถ้า key ไม่ถูกอ้างอิงที่อื่น entry จะถูกลบหลัง mark phase |
| `"v"` | **Weak values:** ถ้า value ไม่ถูกอ้างอิงที่อื่น entry จะถูกลบหลัง mark phase |
| `"kv"` | **Weak keys & values (Ephemeron / fully weak)** |

```mermaid
flowchart LR
    A["1. Mark Roots & Strong Refs"] --> B["2. Skip Weak Entries in __mode tables"]
    B --> C["3. Run __gc Finalizers"]
    C --> D["4. Clear Unmarked Weak Entries & Weak String Pool"]
    D --> E["5. Sweep White Objects"]
```

---

## 3. VM Performance Optimization Plan (จากผล Benchmark จริง)

### 3.1 Baseline Benchmark (`make bench`, `-O2 -DNDEBUG`)

วัดด้วย [run_bench.py](file:///home/antigravity/a-stupid/JustScript/bench/run_bench.py) (median 3 รอบหลัง warmup 1 รอบ, ตรวจผลลัพธ์ตรงกันทุก runtime):

| Benchmark | JustScript (v0.1) | Lua 5.1.5 | Luau 0.751 (VM) | Luau 0.751 (JIT) | เทียบ Lua 5.1.5 |
|---|---:|---:|---:|---:|---:|
| Recursive `fib(32)` | 848.48 ms | 416.80 ms | 257.88 ms | 162.97 ms | 2.04x |
| Numeric `for` loop (5M) | 677.36 ms | 46.37 ms | 47.48 ms | 25.80 ms | **14.61x** |
| Table insert+lookup (100k) | 86.00 ms | 10.14 ms | 11.33 ms | 10.88 ms | **8.48x** |
| Metatable `__add` + `:dot` (200k) | 278.90 ms | 124.53 ms | 51.15 ms | 42.02 ms | 2.24x |
| Closures + upvalues (200k) | 115.76 ms | 70.16 ms | 36.57 ms | 31.22 ms | 1.65x |
| Coroutine yield/resume (200k) | 105.21 ms | 41.28 ms | 22.57 ms | 22.81 ms | 2.55x |

### 3.2 แผนการ Optimize เรียงตามความคุ้มค่า (Impact / Effort)

```mermaid
flowchart TD
    P1["Phase 1: OP_FORPREP + OP_FORLOOP<br/>(1 instruction/iter แทน ~15 opcodes)"] --> P2["Phase 2: Hybrid Array + Hash Table<br/>(O(1) array[] สำหรับ key 0..N)"]
    P2 --> P3["Phase 3: Pre-interned Metamethod Keys<br/>(vm->mm_keys[MM_ADD..MM_GC])"]
    P3 --> P4["Phase 4: Computed-Goto Dispatch<br/>+ Local Register ip/stack_top"]
    P4 --> P5["Phase 5: 64-bit NaN-boxing<br/>(ลด JustValue จาก 16B → 8B)"]
```

1. **Fused Numeric Loop (`OP_FORPREP` + `OP_FORLOOP`)**
   - รวม check condition + increment + branch ไว้ใน opcode เดียว (จัดการ fast-path เมื่อไม่ capture loop var)
   - เป้าหมาย: ลด `Numeric for loop (5M)` จาก **677 ms → < 80 ms**
2. **Hybrid Array + Hash Table (`JustObjTable`)**
   - แยก `JustValue* array; size_t array_count, array_capacity;` ควบคู่กับ `JustTableMap hash;`
   - Integer key `0 <= k < array_capacity` อ่าน/เขียนตรง `tbl->array[k]` ไม่ต้อง hash
   - เป้าหมาย: ลด `Table insert+lookup (100k)` จาก **86 ms → < 15 ms**
3. **Pre-interned Metamethod Keys (`JustMMTag` enum)**
   - Intern `"__index"`, `"__newindex"`, `"__add"`, ..., `"__gc"` ไว้ใน `vm->mm_keys[]` ตั้งแต่ `just_vm_init`
   - เปลี่ยน `just_vm_get_metamethod(vm, v, "__add")` → `just_vm_get_mm(vm, v, MM_ADD)` (เทียบ pointer ตรงๆ ไม่ต้อง hash สตริงซ้ำ)
4. **Computed-Goto Dispatch & Local Cache (`vm_exec.c`)**
   - ใช้ `&&L_OP_...` jump table (Clang/GCC) และ cache `const uint8_t* ip` + `JustValue* slots` ใน local variable เพื่อลด memory reload ทุก opcode
5. **64-bit NaN-boxing (`JustValue`)**
   - บีบ `JustValue` จาก 16 bytes เหลือ 8 bytes (`uint64_t`) ลดการใช้ RAM ครึ่งหนึ่งและเพิ่ม CPU L1/L2 cache hit rate ใน `fib`, `closures`, `tables`
