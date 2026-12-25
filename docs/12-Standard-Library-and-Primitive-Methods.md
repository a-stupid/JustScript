---
title: 12 — Standard Library & Primitive Methods
aliases:
  - Standard Library
  - Primitive Methods
  - stdlib
tags:
  - justscript
  - stdlib
  - primitive-methods
  - string
  - table
  - math
  - json
created: 2026-12-25
status: draft
---

# 12 — Standard Library & Primitive Methods

ย้อนกลับ: [[11-Modern-Syntax-and-Ergonomics]] | หน้าหลัก: [[Home]] | ถัดไป: [[13-Runtime-Debugging-and-Optimization]]

> [!abstract] โครงสร้าง Standard Library แบบ Modular
> ไลบรารีมาตรฐานทั้งหมดอยู่ใน `src/stdlib/` แยก **1 ไฟล์ต่อ 1 ไลบรารี** (`std_math.c`, `std_string.c`, `std_table.c`, `std_io.c`, `std_os.c`, `std_json.c`, `std_coroutine.c`, `std_task.c`, `std_debug.c`) ทุกโมดูลคืนเป็น **`readonly` table** และโหลดผ่าน `require("std/...")` (ดู [[07-Module-System-and-Require]])

---

## 1. Primitive Methods (เรียก Method บน `string` และ `number` ได้โดยตรง)

แบบเดียวกับ Lua/Luau — VM จะผูก **Shared Readonly Metatable** ให้กับ primitive types ทำให้เรียก method ด้วย `:` ได้ทันทีโดยไม่ต้อง `require` ซ้ำทุกครั้ง:

```js
// String Primitive Methods (ผูก __index -> std/string)
s = "  Hello, JustScript!  "
clean = s:trim():lower()           // "hello, justscript!"
parts = "a,b,c":split(",")         // ["a", "b", "c"]
ok    = clean:starts_with("hello") // true
sub   = clean:sub(0, 5)            // "hello"

// Number Primitive Methods (ผูก __index -> number prototype table)
x = (-3.7):abs():floor()           // 3
c = (150):clamp(0, 100)            // 100
```

### การออกแบบในระดับ C VM
- ใน `JustVM` เก็บ:
  - `JustObjTable* string_mt;` (มี `__index = std/string`, `__metatable = "locked"`)
  - `JustObjTable* number_mt;` (มี `__index = number_methods`, `__metatable = "locked"`)
- ใน `OP_GET_METHOD` และ `just_vm_table_get`:
  - เมื่อ receiver เป็น `JUST_OBJ_STRING` → lookup จาก `vm->string_mt`
  - เมื่อ receiver เป็น `JUST_VAL_NUMBER` → lookup จาก `vm->number_mt`
- **ปลอดภัย (Sandbox-friendly):** `string_mt` และ `number_mt` เป็น `readonly` จึงไม่สามารถ monkey-patch ทำลายสคริปต์อื่นได้

---

## 2. `std/string` (`src/stdlib/std_string.c`)

| ฟังก์ชัน | พารามิเตอร์ | คืนค่า | สถานะ | คำอธิบาย |
|---|---|---|---|---|
| `string.len(s)` | `s` | `number` | ✅ มีแล้ว | ความยาวไบต์ของสตริง |
| `string.upper(s)` | `s` | `string` | ✅ มีแล้ว | แปลงเป็นตัวพิมพ์ใหญ่ |
| `string.lower(s)` | `s` | `string` | ✅ มีแล้ว | แปลงเป็นตัวพิมพ์เล็ก |
| `string.sub(s, start [, end])` | `s, start, end` | `string` | ✅ มีแล้ว | ตัดสตริง (0-based, รองรับ index ติดลบ) |
| `string.contains(s, needle)` | `s, needle` | `boolean` | ✅ มีแล้ว | ตรวจว่ามีคำที่ค้นหาหรือไม่ |
| `string.starts_with(s, pre)` | `s, pre` | `boolean` | ✅ มีแล้ว | ตรวจคำขึ้นต้น |
| `string.ends_with(s, suf)` | `s, suf` | `boolean` | ✅ มีแล้ว | ตรวจคำลงท้าย |
| `string.trim(s)` | `s` | `string` | ✅ มีแล้ว | ตัด whitespace หัว-ท้าย |
| `string.split(s, sep)` | `s, sep` | `table` | ✅ มีแล้ว | แยกสตริงเป็น array table |
| `string.replace(s, old, new [, max])` | `s, old, new, max` | `string` | ✅ มีแล้ว | แทนที่สตริงย่อย |
| `string.find(s, needle [, from])` | `s, needle, from` | `number \| nil` | ✅ มีแล้ว | คืน index แรกที่พบ (0-based) หรือ `nil` |
| `string.repeat(s, count)` | `s, count` | `string` | ✅ มีแล้ว | ทำซ้ำสตริง `count` ครั้ง |
| `string.reverse(s)` | `s` | `string` | ✅ มีแล้ว | กลับด้านสตริง |
| `string.byte(s [, idx])` | `s, idx` | `number \| nil` | ✅ มีแล้ว | คืนค่า byte ASCII/UTF-8 ที่ตำแหน่ง `idx` |
| `string.char(...codes)` | `...numbers` | `string` | ✅ มีแล้ว | สร้างสตริงจากเลข byte |
| `string.format(fmt, ...args)` | `fmt, ...` | `string` | ✅ มีแล้ว | จัดรูปแบบสตริง (`%s`, `%d`, `%.2f`, `%x`) |

---

## 3. `std/table` (`src/stdlib/std_table.c`)

| ฟังก์ชัน | พารามิเตอร์ | คืนค่า | สถานะ | คำอธิบาย |
|---|---|---|---|---|
| `table.len(t)` | `t` | `number` | ✅ มีแล้ว | จำนวนสมาชิก array 0-based |
| `table.insert(t, val [, pos])` | `t, val, pos` | `nil` | ✅ มีแล้ว | เพิ่มสมาชิกต่อท้าย (หรือแทรกที่ `pos`) |
| `table.remove(t [, pos])` | `t, pos` | `any` | ✅ มีแล้ว | ลบและคืนสมาชิกตัวท้าย (หรือที่ `pos`) |
| `table.keys(t)` | `t` | `table` | ✅ มีแล้ว | คืน array ของทุก key |
| `table.clone(t)` | `t` | `table` | ✅ มีแล้ว | Shallow copy table + metatable |
| `table.values(t)` | `t` | `table` | ✅ มีแล้ว | คืน array ของทุก value |
| `table.sort(t [, cmp])` | `t, cmp` | `table` | ✅ มีแล้ว | เรียง array in-place (รองรับ custom comparator `(a, b) => a < b`) |
| `table.find(t, value [, from])` | `t, value, from` | `number \| nil` | ✅ มีแล้ว | หา index ของค่าใน array |
| `table.concat(t [, sep, from, to])` | `t, sep, ...` | `string` | ✅ มีแล้ว | รวมสมาชิก array เป็นสตริงเดียว |
| `table.clear(t)` | `t` | `nil` | ✅ มีแล้ว | ล้างทุก entry ใน table โดยคง capacity ไว้ |
| `table.freeze(t)` | `t` | `table` | ✅ มีแล้ว | ล็อก table ให้เป็น `readonly` (แบบ Luau `table.freeze`) |
| `table.isfrozen(t)` | `t` | `boolean` | ✅ มีแล้ว | ตรวจว่า table เป็น `readonly` หรือไม่ |
| `table.pack(...args)` | `...` | `table` | ✅ มีแล้ว | รวมอาร์กิวเมนต์เป็น array table |
| `table.unpack(t [, from, to])` | `t, from, to` | `...values` | ✅ มีแล้ว | กระจายสมาชิก array ออกเป็น multiple return values |

---

## 4. `std/math` (`src/stdlib/std_math.c`)

| ฟังก์ชัน / ค่าคงที่ | สถานะ | คำอธิบาย |
|---|---|---|
| `PI`, `sqrt`, `abs`, `floor`, `ceil`, `round`, `sin`, `cos`, `pow`, `min`, `max`, `clamp` | ✅ มีแล้ว | ฟังก์ชันคณิตศาสตร์พื้นฐาน |
| `HUGE`, `E` | ✅ มีแล้ว | ค่าคงที่ `INFINITY` และค่า `e` |
| `tan`, `asin`, `acos`, `atan`, `atan2` | ✅ มีแล้ว | ตรีโกณมิติครบชุด |
| `log`, `log10`, `exp` | ✅ มีแล้ว | ลอการิทึมและเอกซ์โพเนนเชียล |
| `deg`, `rad` | ✅ มีแล้ว | แปลงองศา ↔ เรเดียน |
| `sign(x)`, `lerp(a, b, t)` | ✅ มีแล้ว | ฟังก์ชันเกม/กราฟิกที่ใช้บ่อย |
| `random([m [, n]])`, `randomseed(seed)` | ✅ มีแล้ว | PRNG (xoshiro256** สม่ำเสมอข้ามแพลตฟอร์ม) |
| `isnan(x)`, `isinf(x)` | ✅ มีแล้ว | ตรวจค่า NaN / Infinity |

---

## 5. `std/json` (`src/stdlib/std_json.c`) ✅

```js
json = require("std/json")

text = json.encode({ user: "Alice", tags: ["dev", "c23"], active: true })
// '{"active":true,"tags":["dev","c23"],"user":"Alice"}'

pretty = json.encode({ a: 1, b: [2, 3] }, true)
data = json.decode(text)
assert(data.user == "Alice" && data.tags[0] == "dev")
```

| ฟังก์ชัน | พารามิเตอร์ | คืนค่า | คำอธิบาย |
|---|---|---|---|
| `json.encode(value [, pretty])` | `any, bool` | `string` | แปลง `table`/`number`/`string`/`bool`/`nil` เป็น JSON (detect cycle กัน infinite recursion) |
| `json.decode(str)` | `string` | `any` | แปลง JSON string เป็น JustScript values (Array เป็น 0-based table, Object เป็น key-value table) |

---

## 6. `std/os` และ `std/io` ✅

### `std/os` (`src/stdlib/std_os.c`)
- ✅ `os.clock()` — เวลา monotonic ความละเอียดสูง (วินาที)
- ✅ `os.getenv(name)` — อ่าน environment variable
- ✅ `os.time()` — Unix timestamp (วินาที)
- ✅ `os.date([fmt, timestamp])` — จัดรูปแบบวันที่/เวลา
- ✅ `os.exit([code])` — จบโปรเซสด้วย exit code
- ✅ `os.args` — `readonly` array ของ CLI arguments ที่ส่งเข้าสคริปต์ (`just app.jus --port 8080`)
- ✅ `os.platform()` — คืน `"linux"`, `"macos"`, หรือ `"windows"`

### `std/io` (`src/stdlib/std_io.c`)
- ✅ `io.file_exists(path)`, `io.read_file(path)`, `io.write_file(path, content)`
- ✅ `io.append_file(path, content)` — เขียนต่อท้ายไฟล์
- ✅ `io.read_line([prompt])` — อ่านข้อมูล 1 บรรทัดจาก `stdin`
- ✅ `io.remove(path)` — ลบไฟล์
- ✅ `io.list_dir(path)` — คืน array ชื่อไฟล์/โฟลเดอร์ใน directory
