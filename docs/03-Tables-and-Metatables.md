---
title: 03 — Tables and Metatables
aliases:
  - Tables
  - Metatables
tags:
  - justscript
  - table
  - metatable
  - lua-style
created: 2026-12-25
status: draft
---

# 03 — Tables and Metatables

ย้อนกลับ: [[02-Modifiers-and-Scoping]] | หน้าหลัก: [[Home]] | ถัดไป: [[04-Coroutine-Library]]

> [!abstract] First-Class Metatable ตั้งแต่ต้น
> JustScript ออกแบบให้ **`Table`** เป็นโครงสร้างข้อมูลหลักเพียงหนึ่งเดียว และมีช่องเก็บ **`metatable`** ฝังอยู่ใน `ObjTable` ตั้งแต่วันแรก (เหมือน Lua) ทำให้ไม่จำเป็นต้องมี `class`, `interface`, หรือ operator overloading แยกต่างหาก

---

## 1. โครงสร้างของ Table

Table หนึ่งตัวใน JustScript ทำหน้าที่ได้ทุกอย่าง:
- **Map / Dictionary:** `{ name: "JustScript", year: 2026 }`
- **Array / List:** `[10, 20, 30]` (เก็บด้วย key ที่เป็นตัวเลข `0, 1, 2, ...`)
- **Object / Prototype:** ผูก method และ behavior ผ่าน `metatable`
- **Module / Namespace:** โมดูลที่ export ด้วย `public` จะถูกส่งออกเป็น `table`

```c
// แนวคิดโครงสร้างในระดับ C (ดูรายละเอียดเพิ่มใน 05-VM-Architecture)
typedef struct ObjTable {
    Obj obj;                    // GC header (type, is_marked, next)
    TableMap entries;           // Hash table สำหรับ key-value ทั่วไป
    struct ObjTable* metatable; // Pointer ไปยัง metatable (NULL ถ้าไม่ได้ตั้ง)
    bool is_readonly;           // ล็อกจาก modifier `readonly`
} ObjTable;
```

---

## 2. Built-in Functions สำหรับ Metatable

| ฟังก์ชัน | การใช้งาน | คำอธิบาย |
|---|---|---|
| `setmetatable(t, mt)` | `setmetatable(v, vec_mt)` | ตั้ง `mt` (หรือ `nil`) เป็น metatable ของ `t` แล้วคืนค่า `t` |
| `getmetatable(t)` | `getmetatable(v)` | คืนค่า metatable ของ `t` (หรือ `nil`) |
| `rawget(t, k)` | `rawget(v, "x")` | อ่านค่า `t[k]` โดยตรง **ไม่ผ่าน `__index`** |
| `rawset(t, k, val)` | `rawset(v, "x", 1)` | เขียนค่า `t[k] = val` โดยตรง **ไม่ผ่าน `__newindex`** *(ยังเคารพ `readonly`)* |
| `rawequal(a, b)` | `rawequal(a, b)` | เปรียบเทียบโดยตรง **ไม่ผ่าน `__eq`** |
| `type(v)` | `type(v)` | คืน raw runtime type ของ VM เสมอ (`"nil"`, `"boolean"`, `"number"`, `"string"`, `"table"`, `"function"`, `"thread"`) **ไม่ผ่าน `__type`** |
| `typeof(v)` | `typeof(v)` | อ่าน `__type` จาก metatable (ถ้ามี) มิฉะนั้นคืนค่าเดียวกับ `type(v)` |

---

## 3. รายการ Metamethods

### Property Access
| Metamethod | Trigger | รูปแบบ |
|---|---|---|
| `__index` | อ่าน `t[k]` หรือ `t.k` แล้วไม่พบ key ใน `t` | `function(self, key)` หรือ `table` |
| `__newindex` | เขียน `t[k] = v` แล้ว key ยังไม่มีใน `t` | `function(self, key, value)` หรือ `table` |

### Arithmetic & Unary Operators
| Metamethod | Trigger | รูปแบบ |
|---|---|---|
| `__add` | `a + b` | `function(a, b)` |
| `__sub` | `a - b` | `function(a, b)` |
| `__mul` | `a * b` | `function(a, b)` |
| `__div` | `a / b` | `function(a, b)` |
| `__mod` | `a % b` | `function(a, b)` |
| `__unm` | `-a` | `function(a)` |
| `__concat` | `a .. b` | `function(a, b)` |
| `__len` | `#a` | `function(a)` |

### Bitwise Operators
| Metamethod | Trigger | รูปแบบ |
|---|---|---|
| `__band` | `a & b` | `function(a, b)` |
| `__bor` | `a \| b` | `function(a, b)` |
| `__bxor` | `a ^ b` | `function(a, b)` |
| `__bnot` | `~a` | `function(a)` |
| `__shl` | `a << b` | `function(a, b)` |
| `__shr` | `a >> b` | `function(a, b)` |

### Comparison Operators
| Metamethod | Trigger | รูปแบบ |
|---|---|---|
| `__eq` | `a == b` (และ `!=`) | `function(a, b)` |
| `__lt` | `a < b` (และ `>`) | `function(a, b)` |
| `__le` | `a <= b` (และ `>=`) | `function(a, b)` |

### Identity, Callable, Conversion & Lifecycle
| Metamethod | Trigger | รูปแบบ |
|---|---|---|
| `__type` | `typeof(t)`, default `tostring(t)` และ VM error message | `string` หรือ `function(self)` |
| `__call` | เรียก table เหมือนฟังก์ชัน `t(x, y)` | `function(self, ...)` |
| `__tostring` | `tostring(t)` / `print(t)` | `function(self)` |
| `__gc` | เมื่อ object กำลังถูกเก็บกวาดโดย [[06-Tracing-GC]] | `function(self)` |

> [!tip] ทำไมมีแค่ `__type` โดยไม่มี `__name`
> JustScript ใช้ `__type` เพียงตัวเดียวสำหรับทุกงานที่เกี่ยวกับชื่อชนิดของ object:
> 1. `typeof(v)` คืนค่าจาก `__type` (เช่น `"Vec2"`) ส่วน `type(v)` ยังคืน `"table"` เสมอ
> 2. ถ้าไม่ได้กำหนด `__tostring` ค่า default ของ `tostring(v)` จะแสดงเป็น `<Vec2 0x...>` แทน `<table 0x...>`
> 3. Runtime error messages ของ VM จะแสดงชื่อจาก `__type` (เช่น `cannot add Vec2 and number`)

---

## 4. ขั้นตอนการค้นหา `__index` ใน VM

```mermaid
flowchart TD
    A["OP_GET_TABLE: t[key]"] --> B{"พบ key ใน t.entries?"}
    B -- "ใช่" --> C["คืนค่า t.entries[key]"]
    B -- "ไม่พบ" --> D{"t.metatable != NULL?"}
    D -- "ไม่ใช่" --> E["คืนค่า nil"]
    D -- "ใช่" --> F{"พบ __index ใน t.metatable?"}
    F -- "ไม่พบ" --> E
    F -- "เป็น function" --> G["เรียก __index(t, key) แล้วคืนผลลัพธ์"]
    F -- "เป็น table" --> H["ค้นหา key ต่อในตาราง __index (วนซ้ำแบบ chain)"]
```

> [!warning] ป้องกัน Infinite Loop
> ใน [[05-VM-Architecture]] ต้องกำหนดความลึกสูงสุดของ `__index` / `__newindex` chain (เช่น `MAX_METATABLE_DEPTH = 100`) เพื่อป้องกัน loop ไม่รู้จบกรณี metatable ชี้วนหาตัวเอง

---

## 5. ตัวอย่างการใช้งานจริง

### ตัวอย่างที่ 1: Vector2 พร้อม `__type` และ Operator Overloading

```js
vec_mt = {}
vec_mt.__type = "Vec2"

vec_mt.__add = function(a, b) {
    return setmetatable({ x: a.x + b.x, y: a.y + b.y }, vec_mt)
}

vec_mt.__tostring = function(self) {
    return "(" + self.x + ", " + self.y + ")"
}

vec_mt.__index = function(self, key) {
    return vec_mt[key]
}

vec_mt.length_sq = function(self) {
    return self.x * self.x + self.y * self.y
}

public const function Vec(x, y) {
    local v = { x: x, y: y }
    return setmetatable(v, vec_mt)
}

a = Vec(3, 4)
b = Vec(1, 2)
c = a + b
print(c)              // (4, 6)
print(a.length_sq(a)) // 25
print(type(a))        // "table"
print(typeof(a))      // "Vec2"
```

### ตัวอย่างที่ 2: Callable Table ด้วย `__call`

```js
counter_mt = {}
counter_mt.__call = function(self) {
    self.n += 1
    return self.n
}

counter = setmetatable({ n: 0 }, counter_mt)
print(counter()) // 1
print(counter()) // 2
```
