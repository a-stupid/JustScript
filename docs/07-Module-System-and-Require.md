---
title: 07 — Module System and Require
aliases:
  - Module System
  - Require
tags:
  - justscript
  - module
  - require
  - package
created: 2026-12-25
status: draft
---

# 07 — Module System and Require

ย้อนกลับ: [[02-Modifiers-and-Scoping]] | หน้าหลัก: [[Home]]

> [!abstract] แนวคิดหลัก
> JustScript ใช้ฟังก์ชัน **`require(specifier)`** แบบ Lua โดยไม่มีเครื่องหมาย `@` นำหน้า แต่แบ่งรูปแบบ specifier ออกเป็น **4 ชนิดที่ชัดเจนและไม่ชนกัน**:
> 1. `std/...` — Built-in Standard Library
> 2. `self/...` — โฟลเดอร์โมดูลภายในโปรเจกต์ที่มีไฟล์ `init.jus`
> 3. `./...`, `../...` — Relative path เทียบกับไฟล์ปัจจุบัน
> 4. ชื่อแพ็กเกจตรงๆ (bare name) เช่น `"json"` — แพ็กเกจจาก Package Manager

---

## 1. รูปแบบการเรียก `require`

| รูปแบบ | ตัวอย่าง | ความหมายและแหล่งที่ค้นหา |
|---|---|---|
| **Standard Library (`std/...`)** | `require("std/math")` <br/> `require("std/task")` | โหลด Built-in Standard Library ที่มากับ VM/Runtime โดยตรง (ไม่ต้องอ่านจากดิสก์) |
| **Self Module (`self/...`)** | `require("self/some")` <br/> `require("self/utils/net")` | โหลดโมดูลแบบโฟลเดอร์จาก root ของโปรเจกต์ **ต้องมีไฟล์ `init.jus` อยู่ในโฟลเดอร์นั้นเท่านั้น** (เช่น `<root>/some/init.jus`) |
| **Relative Path (`./`, `../`)** | `require("./vec")` <br/> `require("../utils/log")` | โหลดไฟล์ `.jus` เทียบกับโฟลเดอร์ของไฟล์ที่เรียก `require` อยู่ ณ ขณะนั้น (`./vec.jus` หรือ `./vec/init.jus`) |
| **Package (Bare Name)** | `require("json")` <br/> `require("http/client")` | โหลดแพ็กเกจภายนอกโดยตรงไม่ต้องใส่ `pkg/` (ค้นหาจากโฟลเดอร์แพ็กเกจของ Package Manager เช่น `packages/` หรือ `.jus_packages/`) |

> [!important] กฎของ `self/...`
> `require("self/some")` ใช้ได้เฉพาะกรณีที่โฟลเดอร์ `some/` มีไฟล์ **`init.jus`** อยู่ข้างใน (`some/init.jus`) เพื่อบังคับให้โมดูลระดับโฟลเดอร์มีจุดเข้าออก (entry point) ที่ชัดเจน

---

## 2. ลำดับการ Resolve Path

```mermaid
flowchart TD
    A["require(specifier)"] --> B{"ขึ้นต้นด้วย std/ ?"}
    B -- "ใช่" --> C["โหลด Built-in Stdlib<br/>(เช่น std/math, std/coroutine, std/task)"]
    B -- "ไม่ใช่" --> D{"ขึ้นต้นด้วย self/ ?"}
    D -- "ใช่" --> E["Resolve จาก project root:<br/>&lt;root&gt;/&lt;path&gt;/init.jus เท่านั้น"]
    D -- "ไม่ใช่" --> F{"ขึ้นต้นด้วย ./ หรือ ../ ?"}
    F -- "ใช่" --> G["Resolve เทียบกับ directory<br/>ของไฟล์ผู้เรียก (.jus หรือ /init.jus)"]
    F -- "ไม่ใช่ (Bare Name)" --> H["โหลด External Package จาก Package Manager<br/>(เช่น packages/json/init.jus)"]
    C --> I["เช็ก Module Cache (loaded)"]
    E --> I
    G --> I
    H --> I
    I -- "มีใน cache แล้ว" --> J["คืนค่า export table เดิมทันที"]
    I -- "ยังไม่มี" --> K["Compile & Run โมดูล -> เก็บลง cache -> คืนค่า"]
```

---

## 3. การ Export และรับค่าจากโมดูล

ทำงานร่วมกับ modifier `public` จาก [[02-Modifiers-and-Scoping]] โดยอัตโนมัติ:

### ฝั่งโมดูลที่ถูกเรียก (`./vec.jus`)
```js
// private ในโมดูล (ไฟล์อื่นมองไม่เห็น)
vec_mt = {}
vec_mt.__type = "Vec2"
vec_mt.__add = function(a, b) {
    return setmetatable({ x: a.x + b.x, y: a.y + b.y }, vec_mt)
}
vec_mt.__tostring = function(self) {
    return "(" .. self.x .. ", " .. self.y .. ")"
}

// public จะถูกรวบรวมเข้า export table ของโมดูลอัตโนมัติ
public const ZERO = setmetatable({ x: 0, y: 0 }, vec_mt)

public const function Vec(x, y) {
    local v = { x: x, y: y }
    return setmetatable(v, vec_mt)
}
```

### ฝั่งผู้เรียก (`./main.jus`)
```js
math = require("std/math")
vec  = require("./vec")
core = require("self/core")   // โหลด <root>/core/init.jus
// json = require("json")     // โหลดจาก package manager ในอนาคต

a = vec.Vec(3, 4)
b = vec.Vec(1, 2)
print(a + b)         // (4, 6)
print(math.sqrt(25)) // 5
```

> [!note] Explicit `return` แบบ Lua
> - โดยปกติ `require` จะคืน **`table` ที่รวมทุก `public` symbol** ของไฟล์นั้น
> - หากไฟล์โมดูลมีคำสั่ง `return value` ที่ระดับ top-level อย่างชัดเจน ค่าที่ `return` จะถูกใช้แทน export table (รองรับสไตล์ Lua ดั้งเดิมด้วย)

---

## 4. Module Caching & Circular Require

1. **Module Cache (Evaluate Once):**
   - ทุกโมดูลที่โหลดสำเร็จจะถูกเก็บไว้ในตาราง cache ของ VM โดยใช้ **canonical path** (เช่น `"std/math"`, `"/abs/path/to/vec.jus"`) เป็น key
   - การเรียก `require("./vec")` ซ้ำจากหลายไฟล์จะได้ `table` เดิมเสมอ ไม่รันไฟล์ซ้ำ
2. **Circular Require:**
   - ขณะที่โมดูลกำลังถูกรันครั้งแรก VM จะลงทะเบียนสถานะ `"loading"` ไว้ก่อน
   - หากเกิดการ `require` วนกลับมาที่ไฟล์เดิมก่อนโหลดเสร็จ จะแจ้ง runtime error (`Circular require detected`) เพื่อป้องกัน state ไม่สมบูรณ์
3. **ความเชื่อมโยงกับ [[06-Tracing-GC]]:**
   - ตาราง Module Cache (`vm.modules`) เป็นหนึ่งใน **GC Root Set** เพื่อไม่ให้ export table ของโมดูลที่โหลดแล้วโดนเก็บกวาดทิ้ง

---

## 5. รายชื่อ `std/*` ที่วางแผนไว้

| Module | หน้าที่ |
|---|---|
| `std/math` | คณิตศาสตร์ (`sqrt`, `sin`, `cos`, `abs`, `floor`, `ceil`, `random`, `PI`) |
| `std/string` | จัดการสตริง (`len`, `sub`, `find`, `split`, `upper`, `lower`, `format`) |
| `std/table` | ยูทิลิตี้สำหรับ table (`insert`, `remove`, `keys`, `len`, `clone`) |
| `std/coroutine` | ไลบรารี [[04-Coroutine-Library]] (`create`, `resume`, `yield`, `status`, `running`, `wrap`) |
| `std/task` | ไลบรารี [[08-Task-Library]] (`spawn`, `defer`, `wait`, `delay`, `cancel`) |
| `std/io` | อ่าน/เขียนไฟล์และ stdin/stdout |
| `std/os` | เวลา, environment variables, exit code |
