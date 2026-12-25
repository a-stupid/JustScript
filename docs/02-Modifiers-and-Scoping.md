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

## 1. 4 Modifiers ของ JustScript

JustScript มี modifier เพียง **4 ตัว** เท่านั้น โดยตัด `let`, `private`, และ `global` ออกทั้งหมด:

| Modifier | ขอบเขตที่ใช้ได้ | ความหมาย |
|---|---|---|
| **`public`** | Module top-level | Export ตัวแปรหรือฟังก์ชันให้โมดูลอื่นเรียกใช้ได้ |
| **`local`** | Block / Function | บังคับประกาศตัวแปรใหม่ใน scope ปัจจุบัน (shadow ตัวแปรชื่อเดียวกันข้างนอกได้) |
| **`const`** | ทุก scope | ห้าม assign ทับตัวแปรหรือชื่อฟังก์ชันนี้ |
| **`readonly`** | ทุก scope | ล็อกโครงสร้างภายในของ `table` ห้ามแก้ไข/เพิ่ม/ลบ key |

> [!important] กฎ Visibility ของ Module
> - **Private by default:** ทุกตัวแปรและฟังก์ชันที่ไม่มี `public` จะมองเห็นได้เฉพาะภายในไฟล์/โมดูลนั้นเท่านั้น
> - **ภายในโมดูลเดียวกันมองเห็นกันหมด:** ทุกฟังก์ชันในไฟล์เดียวกันสามารถเข้าถึงตัวแปรระดับ top-level ของไฟล์นั้นได้โดยไม่ต้องใส่ `public`
> - **ไม่มี `global`:** ป้องกันการรั่วไหลของ state ข้ามโมดูลโดยไม่ตั้งใจ

---

## 2. การทำงานของ Assignment เมื่อไม่มี `let`

เมื่อเขียน `x = expr` โดยไม่มี modifier:

```mermaid
flowchart TD
    A["พบคำสั่ง: x = expr"] --> B{"มี modifier local หรือไม่?"}
    B -- "ใช่ (local x = expr)" --> C["สร้างตัวแปรใหม่ใน scope ปัจจุบันเสมอ"]
    B -- "ไม่ใช่" --> D{"พบ x ใน scope ปัจจุบันหรือ scope ที่ครอบอยู่หรือไม่?"}
    D -- "พบ" --> E{"x เป็น const หรือไม่?"}
    E -- "ใช่" --> F["Error: Cannot reassign const variable"]
    E -- "ไม่ใช่" --> G["อัปเดตค่าของ x ตัวเดิม"]
    D -- "ไม่พบ" --> H["สร้างตัวแปรใหม่ใน scope ปัจจุบัน"]
```

### ตัวอย่าง `local` vs ไม่มี `local`

```js
count = 10

function update_outer() {
    count = 20          // แก้ไข count ของโมดูล (กลายเป็น 20)
}

function use_shadow() {
    local count = 99    // สร้าง count ใหม่เฉพาะในฟังก์ชันนี้ ไม่กระทบตัวข้างนอก
    print(count)        // 99
}

update_outer()
use_shadow()
print(count)            // 20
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
| `local const` | `local const tmp = 5` | ใช่ | ตัวแปร local คงที่ |
| `local readonly` | `local readonly t = { a: 1 }` | ใช่ | Table local ที่ห้ามแก้ไส้ใน |
| `public local` | `public local x = 1` | **ไม่** | ขัดแย้งกัน (`public` ใช้ได้เฉพาะ top-level) |
| `readonly function` | `readonly function f() {}` | **ไม่** | `readonly` ใช้กับค่า table เท่านั้น (ใช้ `const` แทน) |
