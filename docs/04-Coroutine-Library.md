---
title: 04 — Coroutine Library
aliases:
  - Coroutine
  - Coroutines
tags:
  - justscript
  - coroutine
  - stdlib
  - concurrency
created: 2026-12-25
status: draft
---

# 04 — Coroutine Library

ย้อนกลับ: [[03-Tables-and-Metatables]] | หน้าหลัก: [[Home]] | ถัดไป: [[05-VM-Architecture]]

> [!info] ปรัชญาการออกแบบ
> ใน JustScript **`coroutine` เป็น Standard Library** (ไม่ใช่ keyword หรือ modifier อย่าง `async`/`await`) ตามแนวทางของ Lua โดยเป็น **Asymmetric Stackful Coroutine** ที่แต่ละ coroutine มี execution stack และ call frame ของตัวเองใน [[05-VM-Architecture]]

---

## 1. API ของ `coroutine` Library

| ฟังก์ชัน | พารามิเตอร์ | คืนค่า | คำอธิบาย |
|---|---|---|---|
| `coroutine.create(fn)` | `function` | `thread` (coroutine) | สร้าง coroutine ใหม่ในสถานะ `"suspended"` ยังไม่เริ่มรัน |
| `coroutine.resume(co, ...)` | `co`, args | `ok, ...results` | ปลุก coroutine ให้ทำงานต่อ ส่ง args เข้าไป และรับค่าที่ `yield` หรือ `return` กลับมา |
| `coroutine.yield(...)` | values | `...args` | หยุด coroutine ปัจจุบันชั่วคราวและส่งค่ากลับไปยังผู้เรียก `resume` |
| `coroutine.status(co)` | `co` | `string` | คืนสถานะปัจจุบัน: `"suspended"`, `"running"`, `"normal"`, `"dead"` |
| `coroutine.running()` | — | `co, is_main` | คืน coroutine ที่กำลังทำงานอยู่ และ boolean ว่าเป็น main thread หรือไม่ |
| `coroutine.wrap(fn)` | `function` | `function` | สร้าง coroutine แล้วหุ้มเป็นฟังก์ชันที่เรียกใช้เหมือน `resume` ได้ทันที |

---

## 2. วงจรชีวิตของ Coroutine (State Machine)

```mermaid
stateDiagram-v2
    [*] --> suspended : coroutine.create(fn)
    suspended --> running : coroutine.resume(co)
    running --> suspended : coroutine.yield(...)
    running --> normal : เรียก resume ตัวอื่น
    normal --> running : ตัวอื่น yield หรือจบ
    running --> dead : return หรือ runtime error
    dead --> [*]
```

| สถานะ | ความหมาย |
|---|---|
| `"suspended"` | เพิ่งถูกสร้าง หรือถูกหยุดไว้ด้วย `coroutine.yield()` พร้อมถูก `resume` |
| `"running"` | กำลังรันอยู่ในขณะนี้ |
| `"normal"` | กำลังรอ coroutine ลูกที่ตัวเองไปเรียก `resume` ไว้ทำงานให้เสร็จ |
| `"dead"` | จบการทำงานแล้ว (`return` หรือเกิด error) ไม่สามารถ `resume` ซ้ำได้ |

---

## 3. ตัวอย่างการใช้งาน

### ตัวอย่างที่ 1: Generator พื้นฐาน

```js
co = coroutine.create(function(start) {
    local i = start
    while (i < start + 3) {
        coroutine.yield(i)
        i += 1
    }
    return "done"
})

print(coroutine.status(co))      // "suspended"
ok, v1 = coroutine.resume(co, 10) // true, 10
ok, v2 = coroutine.resume(co)     // true, 11
ok, v3 = coroutine.resume(co)     // true, 12
ok, v4 = coroutine.resume(co)     // true, "done"
print(coroutine.status(co))      // "dead"
```

### ตัวอย่างที่ 2: ใช้ `coroutine.wrap` ทำตัวนับ

```js
function range(from, to) {
    return coroutine.wrap(function() {
        for (local i = from; i <= to; i += 1) {
            coroutine.yield(i)
        }
    })
}

next_num = range(1, 3)
print(next_num()) // 1
print(next_num()) // 2
print(next_num()) // 3
print(next_num()) // nil
```

---

## 4. ความเชื่อมโยงกับ VM และ Tracing GC

> [!note] การออกแบบในระดับ C Runtime
> - Coroutine แต่ละตัวคือ heap object ชนิด `ObjThread` (หรือ `ObjCoroutine`) ที่มี `Value stack[]`, `CallFrame frames[]`, และ `ObjUpvalue* open_upvalues` เป็นของตัวเอง
> - ทำให้การ `yield` จากฟังก์ชันที่ซ้อนกันหลายชั้น (stackful) ทำได้ทันทีโดยแค่สลับ pointer ของ `vm.current_thread`
> - ใน [[06-Tracing-GC]] จะต้อง mark stack, call frames และ open upvalues ของ **ทุก coroutine ที่ยังเข้าถึงได้** ไม่ใช่แค่ main thread อย่างเดียว
