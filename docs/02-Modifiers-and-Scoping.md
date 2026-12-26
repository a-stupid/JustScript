---
title: 02 — Modifiers and Scoping
aliases:
  - Modifiers
  - Scoping
tags:
  - justscript
  - modifiers
  - scoping
created: 2026-12-25
status: draft
---

# 02 — Modifiers and Scoping

ย้อนกลับ: [[01-Language-Syntax]] | หน้าหลัก: [[Home]] | ถัดไป: [[03-Tables-and-Metatables]]

---

## 1. 3 Modifiers ของ JustScript

JustScript มี modifier เพียง **3 ตัว** เท่านั้น โดยตัด `let`, `local`, `private`, และ `global` ออกทั้งหมด และใช้ **`:=` (declare)** คู่กับ **`=` (assign)** แบบ Go / Odin แทน:

| Modifier | ขอบเขตที่ใช้ได้ | ความหมาย |
|---|---|---|
| **`public`** | Module top-level | Export ตัวแปรหรือฟังก์ชันให้โมดูลอื่นเรียกใช้ได้ |
| **`const`** | ทุก scope | ห้าม assign ทับตัวแปรหรือชื่อฟังก์ชันนี้ |
| **`readonly`** | ทุก scope | ล็อกโครงสร้างภายในของ `table` ห้ามแก้ไข/เพิ่ม/ลบ key |

> [!important] กฎ Visibility ของ Module
> - **Private by default:** ทุกตัวแปรและฟังก์ชันที่ไม่มี `public` จะมองเห็นได้เฉพาะภายในไฟล์/โมดูลนั้นเท่านั้น
> - **ภายในโมดูลเดียวกันมองเห็นกันหมด:** ทุกฟังก์ชันในไฟล์เดียวกันสามารถเข้าถึงตัวแปรระดับ top-level ของไฟล์นั้นได้โดยไม่ต้องใส่ `public`
> - **ไม่มี `global`:** ป้องกันการรั่วไหลของ state ข้ามโมดูลโดยไม่ตั้งใจ

---

## 2. การประกาศ (`:=`) vs การกำหนดค่าใหม่ (`=`) แบบ Go / Odin

เมื่อไม่มี `let` และ `local`, JustScript แยกเจตนาอย่างชัดเจนด้วยตัวดำเนินการ:
- **`:=`** — **ประกาศตัวแปรใหม่**ใน scope ปัจจุบันเสมอ (สามารถ shadow ตัวแปรชื่อเดียวกันจาก outer scope ได้; แต่ห้ามประกาศซ้ำชื่อเดิมใน scope เดียวกัน ยกเว้น blank identifier `_`)
- **`=`** — **แก้ไขค่าตัวแปรที่มีอยู่แล้ว** (ค้นหาจาก local → upvalue → module; หากไม่มีอยู่จริงจะ error ทันทีเพื่อป้องกัน typo)
- **Modifiers (`public`, `const`, `readonly`)** — เป็นการประกาศเสมอ จึงใช้ได้ทั้ง `=` และ `:=` (เช่น `const PI = 3.14` หรือ `public count := 0`)

```mermaid
flowchart TD
    A["พบคำสั่งตัวแปร"] --> B{"ใช้ := หรือมี modifier หรือไม่?"}
    B -- "ใช่ (x := expr หรือ const x = expr)" --> C{"มี x ใน scope เดียวกันแล้วหรือไม่? (ยกเว้น _)"}
    C -- "มีแล้ว" --> D["Compile Error: Variable already declared in this scope"]
    C -- "ยังไม่มี" --> E["สร้างตัวแปรใหม่ใน scope ปัจจุบัน (shadow ตัวนอกได้)"]
    B -- "ไม่ใช่ (x = expr)" --> F{"พบ x ใน scope ปัจจุบันหรือ scope ที่ครอบอยู่หรือไม่?"}
    F -- "พบ" --> G{"x เป็น const หรือไม่?"}
    G -- "ใช่" --> H["Compile Error: Cannot reassign const variable"]
    G -- "ไม่ใช่" --> I["อัปเดตค่าของ x ตัวเดิม"]
    F -- "ไม่พบ" --> J["Runtime Error: Undefined variable (use ':=' to declare)"]
```

### ตัวอย่าง `:=` vs `=`

```js
count := 10

function update_outer() {
    count = 20          // แก้ไข count ของโมดูล (กลายเป็น 20)
}

function use_shadow() {
    count := 99         // สร้าง count ใหม่เฉพาะในฟังก์ชันนี้ ไม่กระทบตัวข้างนอก
    print(count)        // 99
}

update_outer()
use_shadow()
print(count)            // 20

// Blank identifier '_' สามารถใช้ซ้ำใน scope เดียวกันได้ (เช่นตอนรับค่า pcall)
ok1, _ := pcall(f1)
ok2, _ := pcall(f2)
```

---

## 3. ความแตกต่างระหว่าง `const` และ `readonly`

> [!tip] จำง่ายๆ
> - **`const`** = ล็อก **ตัวแปร (binding)** ห้ามเปลี่ยนไปชี้ค่าอื่น
> - **`readonly`** = ล็อก **ไส้ในของ `table`** ห้ามแก้/เพิ่ม/ลบ key

```js
// 1. const อย่างเดียว: ห้าม reassign ตัวแปร แต่ยังแก้ field ข้างใน table ได้
const user = { name: "Bob" }
user.name = "Alice"   // ทำได้
user = {}             // Error! (const binding)

// 2. readonly อย่างเดียว: ห้ามแก้ field ข้างใน table แต่ reassign ตัวแปรได้
readonly defaults = { timeout: 30 }
defaults.timeout = 60 // Error! (readonly table)
defaults = { timeout: 60 } // ทำได้ (ชี้ไป table ใหม่)

// 3. const + readonly: ล็อกทั้งตัวแปรและไส้ใน table
public const readonly CONFIG = {
    host: "localhost",
    port: 8080
}
CONFIG.port = 9000    // Error!
CONFIG = {}           // Error!
```

> [!note] การทำงานในระดับ VM
> `readonly` จะตั้งค่า flag `is_readonly = true` บน `ObjTable` โดยตรง ทำให้คำสั่ง `OP_SET_TABLE` ใน [[05-VM-Architecture]] สามารถตรวจสอบได้ใน O(1) ก่อนแก้ไขหรือเรียก `__newindex`

---

## 4. การผสม Modifiers ที่ถูกต้อง

| การผสม | ตัวอย่าง | ถูกต้อง? | หมายเหตุ |
|---|---|---|---|
| `public const` | `public const PI = 3.14` | ใช่ | Export ค่าคงที่ |
| `public readonly` | `public readonly data = {}` | ใช่ | Export table ที่ห้ามแก้ไส้ใน |
| `public const readonly` | `public const readonly CFG = {}` | ใช่ | ล็อกทั้ง binding และไส้ใน |
| `public const function` | `public const function Vec(x, y) {}` | ใช่ | Export ฟังก์ชันที่ห้าม assign ทับ |
| `const` ใน block/function | `const tmp = 5` | ใช่ | ตัวแปร local คงที่ |
| `readonly` ใน block/function | `readonly t = { a: 1 }` | ใช่ | Table local ที่ห้ามแก้ไส้ใน |
| `public` ใน block/function | `{ public x = 1 }` | **ไม่** | `public` ใช้ได้เฉพาะ module top-level |
| `readonly function` | `readonly function f() {}` | **ไม่** | `readonly` ใช้กับค่า table เท่านั้น (ใช้ `const` แทน) |
