---
title: 06 — Tracing GC
aliases:
  - Tracing GC
  - Garbage Collector
  - Mark and Sweep
tags:
  - justscript
  - gc
  - memory
  - c-runtime
created: 2026-12-25
status: draft
---

# 06 — Tracing GC

ย้อนกลับ: [[05-VM-Architecture]] | หน้าหลัก: [[Home]]

> [!abstract] แนวคิด
> JustScript ใช้ **Tracing Garbage Collector** แบบ **Tri-color Mark-and-Sweep** ที่ควบคุมการจัดสรรหน่วยความจำทุก byte ผ่านฟังก์ชันเดียว (`reallocate`) ทำให้สามารถติดตามขนาด heap, เก็บกวาด cyclic references (เช่น table ที่ชี้วนหากัน หรือ metatable ที่ชี้วน) ได้อย่างสมบูรณ์ และต่อยอดเป็น Incremental GC ได้ในอนาคต

---

## 1. Tri-color Abstraction

Object ทุกตัวบน heap จะอยู่ใน 1 ใน 3 สถานะระหว่างรอบ GC:

| สี | สถานะในโค้ด C | ความหมาย |
|---|---|---|
| **White** | `is_marked == false` | ยังไม่ถูกเข้าถึง (ถ้าจบ Mark Phase แล้วยังขาวอยู่ = ขยะ จะถูก free) |
| **Gray** | `is_marked == true` + อยู่ใน `gray_stack` | ถูกเข้าถึงแล้ว แต่ยังไม่ได้ไล่ mark ลูกๆ ที่มันชี้ไป |
| **Black** | `is_marked == true` + ถูก pop ออกจาก `gray_stack` | ถูกเข้าถึงแล้ว และลูกๆ ทั้งหมดของมันถูก mark เรียบร้อยแล้ว |

---

## 2. วงจรการทำงานของ GC (Mark-and-Sweep Cycle)

```mermaid
flowchart TD
    T["Alloc เกิน bytes_allocated > next_gc"] --> R["1. Mark Roots<br/>(Stack, Frames, Upvalues, Modules, Threads, Compiler)"]
    R --> TR["2. Trace References<br/>(Pop จาก gray_stack แล้ว mark ลูกๆ)"]
    TR --> W["3. Remove Weak Refs<br/>(ลบ White strings ออกจาก string interning table)"]
    W --> S["4. Sweep<br/>(เดิน linked list ของ Obj: free สีขาว, รีเซ็ตสีดำเป็นขาว)"]
    S --> U["5. Update Threshold<br/>(next_gc = bytes_allocated * GC_HEAP_GROW_FACTOR)"]
```

---

## 3. Root Set ที่ต้อง Mark

GC จะไม่ลบ object ใดๆ ที่เข้าถึงได้จาก **Root Set** ต่อไปนี้:
1. **Active Thread / Coroutine Stacks:** ทุก `Value` บน stack ของ `main_thread` และ coroutine ที่ยัง active ([[04-Coroutine-Library]])
2. **Call Frames:** `ObjClosure*` ของทุก `CallFrame` ที่กำลังทำงาน
3. **Open Upvalues:** linked list ของ `ObjUpvalue*` ที่ยังเปิดอยู่
4. **Module Scope, Exports & Cache:** `Table` ของตัวแปรระดับ module, `public` exports และ `vm.modules` cache ([[07-Module-System-and-Require]])
5. **Task Scheduler Queues:** `ready_queue` และ `timer_queue` ของ `std/task` ([[08-Task-Library]])
6. **Pre-interned Metamethod Names:** ชื่อสตริงอย่าง `"__index"`, `"__add"`, `"__type"`, `"__tostring"` ที่ VM แคชไว้
7. **Compiler Roots:** กรณี GC ทำงานระหว่างคอมไพล์ (ป้องกัน `ObjFunction` ที่กำลังสร้างโดนเก็บทิ้ง)

---

## 4. การ Trace Object แต่ละชนิด (Blacken)

เมื่อ pop object ออกจาก `gray_stack`:

| ObjType | สิ่งที่ต้อง mark ต่อ |
|---|---|
| `OBJ_STRING` | ไม่มีลูก (leaf node) |
| `OBJ_TABLE` | ทุก key และ value ใน `entries` **+ `table->metatable` pointer** |
| `OBJ_FUNCTION` | `name` (`ObjString*`) + `chunk.constants` ทั้งหมด |
| `OBJ_CLOSURE` | `function` (`ObjFunction*`) + array ของ `upvalues[]` |
| `OBJ_UPVALUE` | ค่า `closed` value |
| `OBJ_THREAD` | `stack[]`, `frames[]`, `open_upvalues`, `caller` thread |

> [!warning] จุดที่ห้ามลืมสำหรับ Metatable
> `ObjTable` ทุกตัวต้อง `mark_object((Obj*)table->metatable)` เสมอ มิฉะนั้น metatable ที่ไม่ได้เก็บไว้ในตัวแปรอื่นจะโดน GC เก็บทิ้งทั้งที่ table ยังใช้งานอยู่

---

## 5. String Interning กับ Weak References

- JustScript ทำ **String Interning** (เก็บสตริงที่ไม่ซ้ำกันไว้ใน `vm.strings` hash table) เพื่อให้การเปรียบเทียบสตริง `a == b` ทำได้ใน $O(1)$ ด้วยการเทียบ pointer
- `vm.strings` ต้องถือเป็น **Weak Reference** — ก่อนเข้า Sweep Phase ต้องลบ entry ที่ชี้ไปยัง `ObjString` ที่ยังไม่ถูก mark (สีขาว) ออกจาก `vm.strings` เพื่อไม่ให้เกิด dangling pointer

---

## 6. การจัดการ Trigger & Debug Mode

- **Dynamic Heap Threshold:**
  - เริ่มต้น `next_gc = 1024 * 1024` (1 MB)
  - หลัง sweep แต่ละครั้ง ตั้ง `next_gc = bytes_allocated * 2` (`GC_HEAP_GROW_FACTOR = 2`)
- **Stress Test Mode (`DEBUG_STRESS_GC`):**
  - เปิด flag นี้ตอนรัน test เพื่อบังคับให้ GC ทำงาน **ทุกครั้งที่มีการ allocate** ซึ่งเป็นวิธีหา GC bug (missing roots / premature free) ที่ดีที่สุดในภาษา C
- **GC Logging (`DEBUG_LOG_GC`):**
  - พิมพ์ log ตอน allocate, mark, blacken, free และสรุปจำนวน byte ที่เก็บกวาดได้
