---
title: 01 — Language Syntax
aliases:
  - Language Syntax
  - Syntax
tags:
  - justscript
  - syntax
  - language
created: 2026-12-25
status: draft
---

# 01 — Language Syntax

กลับไปหน้าหลัก: [[Home]] | ถัดไป: [[02-Modifiers-and-Scoping]]

> [!info] แนวคิดหลัก
> JustScript ใช้บล็อกปีกกา `{ }` แบบตระกูล C/JS แต่ตัดคำฟุ่มเฟือยอย่าง `let`, `var`, `class` และ type annotation ออกทั้งหมด เพื่อให้เขียนสคริปต์ได้สั้นและตรงประเด็นที่สุด

---

## 1. Comments & Semicolons

```js
// Single-line comment

/*
   Multi-line comment
*/
```

- **Semicolon (`;`) ไม่บังคับ** — การขึ้นบรรทัดใหม่ถือเป็นการจบ statement โดยอัตโนมัติ (แต่สามารถใส่ `;` ได้หากต้องการเขียนหลายคำสั่งในบรรทัดเดียว)

---

## 2. Runtime Values (No Static Types)

ถึงแม้ภาษาจะไม่มี type annotation แต่ค่าที่ทำงานใน runtime ([[05-VM-Architecture]]) มี 7 ชนิดพื้นฐาน (ตรวจสอบด้วย `type(v)` หรือ `typeof(v)` ดูเพิ่มใน [[03-Tables-and-Metatables]]):

| ชนิดค่า | ตัวอย่าง | คำอธิบาย |
|---|---|---|
| `nil` | `nil` | ไม่มีค่า (falsy) |
| `boolean` | `true`, `false` | ค่าความจริง (`false` และ `nil` เท่านั้นที่เป็น falsy) |
| `number` | `42`, `3.14`, `-0.5` | ตัวเลข IEEE-754 double (64-bit) |
| `string` | `"hello"`, `'world'` | ข้อความแบบ immutable (interned) |
| `table` | `{ x: 1 }`, `[10, 20]` | โครงสร้างข้อมูลหลัก รองรับ [[03-Tables-and-Metatables]] |
| `function` | `function(x) { return x }` | First-class closure |
| `thread` | `coroutine.create(fn)` | Coroutine execution state ([[04-Coroutine-Library]]) |

> [!note] Truthiness แบบ Lua
> มีเพียง `nil` และ `false` เท่านั้นที่ถือเป็นเท็จ — ค่า `0`, `""`, และ `{}` ถือเป็น **จริง (truthy)** ทั้งหมด

---

## 3. การประกาศตัวแปรและฟังก์ชัน

รูปแบบทั่วไปของ declaration ใน JustScript คือ:

```ebnf
variable_decl ::= IDENT ":=" expr
                | modifiers IDENT ("=" | ":=") expr
assignment    ::= IDENT "=" expr
function_decl ::= [modifiers] "function" IDENT "(" [param_list] ")" block
```

*(ดูรายละเอียด modifiers ทั้ง 3 ตัวและกฎ `:=` vs `=` ได้ที่ [[02-Modifiers-and-Scoping]])*

```js
// ประกาศตัวแปรใหม่ด้วย := (ไม่มี let หรือ local)
count := 0
name := "JustScript"

// แก้ไขค่าตัวแปรที่มีอยู่แล้วด้วย =
count = count + 1

// ใส่ modifier (ใช้ = หรือ := ก็ได้)
public const PI = 3.14159
public readonly config = { debug: false }

// ฟังก์ชันแบบมีชื่อ
function add(a, b) {
    return a + b
}

// ฟังก์ชันพร้อม modifiers
public const function Vec(x, y) {
    t := { x: x, y: y }
    return setmetatable(t, vec_mt)
}

// Anonymous function (function expression)
vec_mt := {}
vec_mt.__tostring = function(self) {
    return "(" + self.x + ", " + self.y + ")"
}
vec_mt.__index = function(self, key) {
    return vec_mt[key]
}
```

### 3.1 Method Syntax (`:` และ `.`)

รองรับการประกาศและเรียก method แบบ Lua บน Table + Metatable:

```js
Signal := {}
Signal.__index = Signal

function Signal.Once(self, cb) {
    // ประกาศฟังก์ชันบน table ด้วย '.' (ต้องรับ self เอง)
}

function Signal:Connect(cb) {
    // ประกาศ method ด้วย ':' (แทรกพารามิเตอร์ self ให้อัตโนมัติ)
}

sig:Connect(handler) // evaluate `sig` แค่ครั้งเดียว แล้วส่ง `sig` เป็น self
```

### 3.2 Default Parameters และ Named Arguments

รองรับการกำหนดค่าเริ่มต้นให้พารามิเตอร์และเรียกส่งค่าตามชื่อพารามิเตอร์ด้วย `=` (ไม่ชนกับ `:` ของ method call):

```js
function greet(name = "Hello World", age = 0) {
    return name .. " (" .. age .. ")"
}

greet()                        // "Hello World (0)"
greet(age = 10)                // "Hello World (10)"
greet(age = 20, name = "Alice") // "Alice (20)"
```

---

## 4. Tables & Arrays

ใน JustScript ทั้ง `{ ... }` และ `[ ... ]` สร้าง **`table`** เหมือนกัน (ดูเพิ่มใน [[03-Tables-and-Metatables]]):

```js
// Map / Object style
user = {
    name: "Alice",
    score: 100,
    ["special-key"]: true
}

// Array / List style (0-based หรือ 1-based กำหนดได้ใน spec; แนะนำ 0-based ให้เข้ากับ C/JS syntax)
nums = [10, 20, 30]

// การเข้าถึง field
print(user.name)      // "Alice"
print(user["score"])  // 100
print(nums[0])        // 10
```

---

## 5. Operators

| กลุ่ม | ตัวดำเนินการ | หมายเหตุ |
|---|---|---|
| Arithmetic | `+`, `-`, `*`, `/`, `%` | รองรับ override ผ่าน Metatable (`__add`, `__sub`, ...) |
| Bitwise (64-bit) | `&`, `|`, `^`, `~`, `<<`, `>>` | แปลงเป็นจำนวนเต็ม 64-bit (`int64_t`) และรองรับ `__band`, `__bor`, `__bxor`, `__bnot`, `__shl`, `__shr` |
| Unary | `-`, `!`, `~`, `#` | `#t` ใช้หาความยาว (รองรับ `__len`) |
| Concatenation | `..` | ต่อสตริง / รองรับ `__concat` |
| Comparison | `==`, `!=`, `<`, `<=`, `>`, `>=` | รองรับ `__eq`, `__lt`, `__le` |
| Logical | `&&`, `||` | Short-circuit evaluation |
| Ternary | `cond ? a : b` | Expression แบบเงื่อนไข |
| Assignment | `=` | กำหนดค่า / ประกาศตัวแปร ([[02-Modifiers-and-Scoping]]) |
| Compound Assignment | `+=`, `-=`, `*=`, `/=`, `%=`, `..=`, `&=`, `|=`, `^=`, `<<=`, `>>=` | แปลงเป็น read + op + write (รองรับทั้งตัวแปรและ `table[k]`) |

---

## 6. Control Flow

### 6.1 Branching (`if`, `match`, Ternary)

```js
// if / else if / else (วงเล็บ () ไม่บังคับ — เขียนได้ทั้งสองแบบ)
if x > 10 {
    print("big")
} else if x > 0 {
    print("small")
} else {
    print("non-positive")
}

// if with init statement (สไตล์ Go/C++17 — ตัวแปรอยู่ใน scope ของ if/else นี้เท่านั้น)
if const data = get_score(); data >= 100 {
    print("high: " .. data)
} else {
    print("low: " .. data)
}

// ใช้คู่กับ pcall()
if ok, err = pcall(risky); !ok {
    print("failed: " .. err)
}

// Ternary expression
label = x > 0 ? "positive" : "non-positive"

// match expression / statement (ไม่ fallthrough และคืนค่าได้)
msg = match status {
    200 => "OK",
    404 => "Not Found",
    500, 502, 503 => "Server Error",
    _ => "Unknown"
}
```

> [!note] ทำไมใช้ `match` แทน `switch`
> - ไม่มี fallthrough bug แบบ C (ไม่ต้องคอยใส่ `break` ทุก case)
> - เป็น **expression** ที่คืนค่าเก็บใส่ตัวแปรได้ทันที (`msg = match ... { ... }`)
> - รองรับหลายค่าในแขนเดียว (`500, 502, 503 => ...`) และ wildcard `_` แทน `default`

### 6.2 Loops (`while`, `do ... while`, `for`, `for ... in`)

```js
// while loop (รองรับ init statement เช่นเดียวกับ if)
while local i = 0; i < 5 {
    print(i)
    i += 1
}

// do ... while loop (รันอย่างน้อย 1 รอบ)
do {
    i -= 1
} while (i > 0)

// Luau-style numeric for loop (ไม่ต้องเขียน local หรือวงเล็บ, default step = 1)
for i = 0, 9 {
    if (i == 3) { continue }
    if (i == 8) { break }
    print(i)
}

// Numeric for แบบกำหนด step เอง (เช่น นับถอยหลังทีละ -2)
for i = 10, 0, -2 {
    print(i)
}

// Generic for ... in loop (รองรับ pairs / ipairs / coroutine และ iterate table ตรงๆ แบบ Luau)
for k, v in pairs(user) {
    print(k, v)
}

for k, v in user {
    print(k, v)
}
```

### 6.3 Multiple Return Values

ฟังก์ชันใน JustScript สามารถคืนค่าได้หลายตัวแบบ Lua:

```js
function divmod(a, b) {
    return (a - a % b) / b, a % b
}

q, r = divmod(17, 5) // q = 3, r = 2
```

---

## 7. Error Handling (`pcall` / `xpcall`)

JustScript ใช้รูปแบบ **Protected Call** แบบ Lua แทน `try / catch` เพื่อให้ syntax เล็ก เรียบง่าย และทำงานร่วมกับ multiple return values ได้ลงตัว:

| ฟังก์ชัน | การใช้งาน | คำอธิบาย |
|---|---|---|
| `error(msg)` | `error("invalid input")` | โยน runtime error ออกจาก call stack ปัจจุบัน |
| `pcall(fn, ...)` | `ok, res = pcall(risky, 1, 2)` | รัน `fn` แบบปลอดภัย คืน `true, ...results` หรือ `false, err_msg` |
| `xpcall(fn, handler, ...)` | `ok, res = xpcall(risky, on_err)` | เหมือน `pcall` แต่เรียก `handler(err)` ก่อน unwind stack (เหมาะเก็บ stack trace) |

```js
ok, result = pcall(function() {
    error("something went wrong")
})

if (!ok) {
    print("Caught error: " .. result)
}
```

---

## 8. Reserved Keywords

รายการ keyword ทั้งหมดในภาษา (ตั้งใจให้เล็กที่สุด):

`public`, `local`, `const`, `readonly`, `function`, `return`, `if`, `else`, `match`, `while`, `do`, `for`, `in`, `break`, `continue`, `true`, `false`, `nil`

> [!tip] สังเกตว่า `coroutine`, `task`, `pcall`, `xpcall`, `require` ไม่ใช่ keyword
> ทั้งหมดเป็น built-in functions หรือ standard libraries (`std/*`) ทำให้ตัวภาษาเล็กและยืดหยุ่นมาก ดูรายละเอียดที่ [[04-Coroutine-Library]], [[08-Task-Library]] และ [[07-Module-System-and-Require]]
