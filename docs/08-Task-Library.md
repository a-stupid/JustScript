---
title: 08 — Task Library
aliases:
  - Task Library
  - Task Scheduler
tags:
  - justscript
  - task
  - stdlib
  - concurrency
  - scheduler
created: 2026-12-25
status: draft
---

# 08 — Task Library

ย้อนกลับ: [[04-Coroutine-Library]] | หน้าหลัก: [[Home]]

> [!abstract] คู่หูของ `std/coroutine`
> - **`std/coroutine`** ([[04-Coroutine-Library]]) คือ low-level primitive สำหรับสร้างและ `resume`/`yield` ด้วยมือ
> - **`std/task`** คือ **High-level Cooperative Scheduler** ที่ทำงานบน `coroutine` + Event Loop ของ [[05-VM-Architecture]] ช่วยให้สั่งรันงานพร้อมกัน, หน่วงเวลา และยกเลิก task ได้โดยไม่ต้องเขียน scheduler เอง

---

## 1. การเรียกใช้งาน

```js
task = require("std/task")
```

*(ดูระบบโมดูลเพิ่มเติมที่ [[07-Module-System-and-Require]])*

---

## 2. API ของ `std/task`

| ฟังก์ชัน | พารามิเตอร์ | คืนค่า | คำอธิบาย |
|---|---|---|---|
| `task.spawn(fn, ...)` | `fn` (หรือ `thread`), args | `thread` | สร้าง coroutine และเริ่มรัน **ทันที** (จนกว่าจะจบหรือ `yield`) |
| `task.defer(fn, ...)` | `fn` (หรือ `thread`), args | `thread` | นำ task เข้าคิวเพื่อรันในรอบถัดไปของ scheduler (ไม่รันทันที) |
| `task.wait(seconds)` | `number` (optional, default `0`) | `number` | หยุด task ปัจจุบัน (`yield`) แล้วให้ scheduler ปลุกเมื่อครบเวลา คืนเวลาจริงที่รอไป |
| `task.delay(seconds, fn, ...)` | `seconds`, `fn`, args | `thread` | หน่วงเวลาตามที่กำหนดแล้วค่อยรัน `fn` |
| `task.cancel(co)` | `thread` | `nil` | ยกเลิก task ที่ค้างอยู่ใน ready/timer queue และเปลี่ยนสถานะเป็น `"dead"` |

---

## 3. การทำงานของ Scheduler Loop

```mermaid
flowchart TD
    A["VM เริ่มรันสคริปต์หลัก"] --> B{"มี task ใน Ready Queue?"}
    B -- "มี" --> C["Pop task -> resume coroutine"]
    C --> B
    B -- "ไม่มี" --> D{"มี task ใน Timer Queue?"}
    D -- "ไม่มี" --> E["จบโปรแกรม"]
    D -- "มี" --> F["Sleep จนถึงเวลาของ timer ตัวถัดไป"]
    F --> G["ย้าย timer ที่ครบเวลาเข้า Ready Queue"]
    G --> B
```

---

## 4. ตัวอย่างการใช้งาน

### ตัวอย่างที่ 1: รันหลายงานพร้อมกันแบบ Cooperative

```js
task = require("std/task")

worker = task.spawn(function(name) {
    for (local i = 1; i <= 3; i += 1) {
        print(name .. " tick " .. i)
        task.wait(0.5)
    }
}, "Worker-A")

task.delay(0.75, function() {
    print("Cancelling worker...")
    task.cancel(worker)
})
```

### ตัวอย่างที่ 2: ใช้ `task.defer` จัดลำดับการทำงาน

```js
task = require("std/task")

task.defer(function() {
    print("2: runs on next scheduler cycle")
})

print("1: runs immediately")
```

---

## 5. ความเชื่อมโยงกับ Tracing GC

> [!warning] GC Roots ของ Scheduler
> `Ready Queue` และ `Timer Queue` ของ scheduler ต้องถูกรวมอยู่ใน **GC Root Set** ของ [[06-Tracing-GC]] เสมอ เพื่อป้องกันไม่ให้ coroutine ที่กำลัง `task.wait()` หรือ `task.delay()` โดนเก็บกวาดทิ้งแม้จะไม่ได้เก็บตัวแปรอ้างอิงไว้ในสคริปต์
