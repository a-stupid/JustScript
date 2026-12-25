---
title: 11 — Modern Syntax & Ergonomics (v1.1)
aliases:
  - Modern Syntax
  - Enum and Variadic
tags:
  - justscript
  - syntax
  - enum
  - variadic
  - overload
  - v1.1
created: 2026-12-25
status: draft
---

# 11 — Modern Syntax & Ergonomics (v1.1)

ย้อนกลับ: [[10-Analyzer-and-LSP]] | หน้าหลัก: [[Home]] | ถัดไป: [[12-Standard-Library-and-Primitive-Methods]]

> [!abstract] เป้าหมายของ v1.1
> เติมไวยากรณ์ที่ทำให้การเขียนสคริปต์จริงใน JustScript สั้น อ่านง่าย และทรงพลังขึ้น โดยยังคงยึดหลัก **"Just script. No types."** — ทุกฟีเจอร์ compile ลง **Table + Metatable + Bytecode เดิม** ไม่มี static type system แฝง

---

## 1. `enum` (Immutable Value & Bitflag Table)

เนื่องจาก JustScript มีทั้ง **`match` expression**, **`readonly` table** และ **64-bit bitwise operators** การมี `enum` จึงช่วยจัดกลุ่มค่าคงที่และ bitflag ได้สะอาดมากโดยไม่เพิ่ม type system

### ไวยากรณ์

```ebnf
enum_decl ::= [ "public" | "local" ] "enum" IDENT "{" enum_member ("," enum_member)* [","] "}"
enum_member ::= IDENT [ "=" expr ]
```

### ตัวอย่างการใช้งาน

```js
// 1. Auto-increment เริ่มจาก 0 (0, 1, 2, ...)
enum State {
    Idle,
    Running,
    Paused,
}

// 2. กำหนดค่าเอง + Bitwise Flags (อ้างอิง member ก่อนหน้าได้!)
public enum Permission {
    None  = 0,
    Read  = 1 << 0,
    Write = 1 << 1,
    Exec  = 1 << 2,
    All   = Read | Write | Exec,
}

perms = Permission.Read | Permission.Write
can_write = (perms & Permission.Write) != 0 // true

// 3. ใช้งานคู่กับ match ได้อย่างเป็นธรรมชาติ
label = match (current_state) {
    State.Idle    => "waiting",
    State.Running => "busy",
    State.Paused  => "paused",
    _             => "unknown",
}
```

### การทำงานในระดับ Runtime (Zero Type Bloat)
- `enum Name { ... }` จะถูก desugar เป็น **`const readonly` Table** ที่มี metatable `__type = "Enum"`
- ไม่สามารถแก้ไขค่า member (`State.Idle = 99` → runtime error จาก `readonly`) และไม่สามารถ reassign ตัวแปร `State` (`compile error` จาก `const`)
- รองรับ `public enum` (export ออกจากโมดูล) และ `local enum` (จำกัดใน block scope)
- ถ้า member ไม่ระบุค่า จะบวกเพิ่มทีละ `1` จาก member ก่อนหน้า (หรือเริ่มจาก `0` สำหรับตัวแรก)

---

## 2. Variadic / Rest Parameters (`...args`) และ Spread (`...arr`)

จำเป็นมากสำหรับระบบ Event/Signal (`Signal:Fire(...)`), Wrapper functions, และ Logger ที่รับอาร์กิวเมนต์ไม่จำกัดจำนวน

### ไวยากรณ์

```js
// รับอาร์กิวเมนต์ที่เหลือทั้งหมดรวมเป็น 0-based array table ชื่อ `args`
function log(prefix, ...args) {
    for i = 0, #args - 1 {
        print(prefix .. ": " .. tostring(args[i]))
    }
}

// ใช้กับ Signal / Event Pattern แบบ Roblox
function Signal:Fire(...args) {
    for i = 0, self.count - 1 {
        local entry = self.listeners[i]
        entry.cb(...args) // Spread ส่งต่อทุกอาร์กิวเมนต์!
    }
}

// Spread ใน Array Literal และ Function Call
base = [1, 2]
merged = [0, ...base, 3, 4] // [0, 1, 2, 3, 4]
max_val = math.max(...merged)
```

### กฎการออกแบบ
- `...rest` ต้องอยู่เป็นพารามิเตอร์ตัวสุดท้ายของฟังก์ชันเท่านั้น
- สามารถใช้ร่วมกับ Default Parameters และ Named Arguments ได้:
  - พารามิเตอร์ที่มีชื่อรับค่าปกติ ส่วนอาร์กิวเมนต์ตำแหน่งที่เกินมาจะถูกรวมลงใน `rest` table (`0..n-1`)
- ในระดับ VM: `JustObjFunction` เพิ่ม flag `bool is_variadic` และ opcode `OP_CALL_SPREAD` สำหรับตอนส่ง `...arr`

---

## 3. Built-in `tonumber(v [, base])`

แปลงค่าเป็น `number` (คู่กับ `tostring(v)` ที่มีอยู่แล้ว):

| การเรียก | ผลลัพธ์ | คำอธิบาย |
|---|---|---|
| `tonumber("42")` | `42` | แปลงทศนิยม/จำนวนเต็มฐาน 10 |
| `tonumber("3.14")` | `3.14` | รองรับ floating-point และ scientific (`"1e5"`) |
| `tonumber("ff", 16)` | `255` | รองรับฐาน 2–36 |
| `tonumber("1010", 2)` | `10` | แปลงเลขฐาน 2 |
| `tonumber("abc")` | `nil` | แปลงไม่ได้คืน `nil` (ไม่ throw error แบบ Lua) |
| `tonumber(123)` | `123` | ถ้าเป็น `number` อยู่แล้วคืนค่าเดิม |

---

## 4. String Interpolation (Backtick Template Strings)

ใช้ backtick `` `...` `` เพื่อแทรกนิพจน์ `${expr}` โดยเรียก `tostring()` อัตโนมัติ (เคารพ `__tostring` metamethod!):

```js
name = "Alice"
score = 95
msg = `Player ${name} scored ${score} (${score >= 50 ? "PASS" : "FAIL"})`
```

- Compiler แปลงเป็นลำดับ `OP_CONCAT` โดยตรง ไม่ต้องเพิ่ม opcode ใหม่
- รองรับ escape `\${` และ `` \` ``

---

## 5. Optional Chaining (`?.`) และ Nullish Coalescing (`??`)

ช่วยลด boilerplate การเช็ก `nil` ในภาษา dynamic:

```js
// Optional chaining: ถ้าฝั่งซ้ายเป็น nil จะหยุดและคืน nil ทันที ไม่ throw error
city = user?.address?.city
first = items?.[0]
res = callback?.(10, 20)

// Nullish coalescing: ใช้ค่าฝั่งขวาเฉพาะเมื่อฝั่งซ้ายเป็น nil (ไม่รวม false หรือ 0!)
port = config?.port ?? 3000
enabled = config?.enabled ?? true // ถ้า config.enabled == false จะยังคงเป็น false!
```

> [!tip] ทำไม `??` ถึงสำคัญกว่า `||` ใน JustScript?
> เพราะ `false || true` จะได้ `true` แต่ `false ?? true` ยังคงได้ `false` (ทำงานเฉพาะเมื่อเป็น `nil`)

---

## 6. Short Lambda (`(params) => expr`)

ลดความยาวเวลาส่ง callback สั้นๆ ให้ Signal, `table.sort`, หรือ `task.spawn`:

```js
// Expression body (คืนค่าอัตโนมัติ)
double = (x) => x * 2
add = (a, b = 1) => a + b

sig:Connect((v) => `received: ${v}`)
table.sort(nums, (a, b) => a < b)

// Block body
worker = task.spawn(() => {
    task.wait(0.1)
    print("done")
})
```

---

## 7. Automatic Function Overloads (Arity-only — ไม่ต้องมี keyword)

รองรับการประกาศ `function` หลายรูปแบบภายใต้ชื่อเดียวกันได้ทันที **โดยไม่ต้องใส่ keyword `overload`** — ภาษาจะตรวจสอบและแยกตาม **จำนวนพารามิเตอร์ (Arity-only)** ให้อัตโนมัติแบบ **O(1)**

### กฎการออกแบบ
- ประกาศ `function foo(...) {}` ครั้งเดียว → เก็บเป็นฟังก์ชันปกติ (`JustObjClosure`, 0 overhead และใช้ default/named args ได้เต็มรูปแบบ)
- ประกาศ `function foo(...) {}` ซ้ำด้วย **จำนวนพารามิเตอร์ (arity) ต่างกัน** → ภาษาอัปเกรดเป็น overload set (`JustObjOverload`) ให้อัตโนมัติ
- ประกาศ `function foo(...) {}` ซ้ำด้วย **arity เท่าเดิม** → แทนที่ตัวเดิม (REPL และ hot-reload แก้ไขฟังก์ชันเดิมได้ตามปกติ)
- **ห้ามผสม default parameter (`=`) เข้ากับชุด overload** เพื่อตัดปัญหา arity ชนกัน/กำกวมทิ้ง 100%
- รองรับ **Variadic Fallback** (`...args`) สำหรับจับจำนวน arg ที่ไม่ตรง exact arity

### ตัวอย่างการใช้งาน

```js
// 1. แยกตามจำนวนพารามิเตอร์ (Arity) — เขียน function ธรรมดาได้เลย!
function range(stop) {
    return range(0, stop, 1)
}
function range(start, stop) {
    return range(start, stop, 1)
}
function range(start, stop, step) {
    local out = {}
    local k = 0
    for i = start, stop - 1, step {
        out[k] = i
        k += 1
    }
    return out
}

// 2. Constructor / Factory สั้นๆ
function Color(hex)        { return { r: (hex >> 16) & 255, g: (hex >> 8) & 255, b: hex & 255, a: 255 } }
function Color(r, g, b)    { return { r: r, g: g, b: b, a: 255 } }
function Color(r, g, b, a) { return { r: r, g: g, b: b, a: a } }

// 3. ใช้งานร่วมกับ Method Syntax และ Variadic Fallback
function Logger:Write(msg) {
    print(self.tag .. ": " .. msg)
}
function Logger:Write(fmt, ...args) {
    print(self.tag .. ": " .. fmt .. " [" .. tostring(#args) .. "]")
}
```

### กฎการจับคู่ Overload (O(1) Dispatch Rules)
1. **Exact Arity Match (O(1)):** เปิดตาราง `exact[arg_count]` กระโดดเข้าฟังก์ชันตรงๆ
2. **Variadic Fallback:** ถ้าไม่มี exact match ให้เลือก variadic overload ที่ `min_arity <= arg_count` (เลือกตัวที่ `min_arity` มากสุด/เฉพาะเจาะจงสุด)
3. **เมื่อไม่ตรงกับ overload ใดเลย:** throw runtime error พร้อมระบุจำนวนอาร์กิวเมนต์ที่ส่งมา
4. **โครงสร้างใน VM (`JustObjOverload`):**
   - เป็น first-class object ชนิด `JUST_OBJ_OVERLOAD` ที่ส่งเป็น callback หรือเก็บใน table ได้ (`type(range) == "function"`, `typeof(range) == "function"`)
   - รองรับ `public function`, `local function`, method `Obj:Method(...)` / `Obj.Method(...)` (ตรวจจาก raw field ของ table โดยตรง ไม่ไปปนกับ `__index` ของ parent)

---

## 8. การวนลูปแบบ Luau (ไม่มี `pairs` เป็นตัวบังคับ)

> [!info] แนวทาง Iteration ของ JustScript
> JustScript ใช้ลูปแบบ **Luau** ทั้งหมด ไม่ต้องเขียน `local` หรือวงเล็บ:
> - **Numeric for:** `for i = 0, n - 1 { ... }` และ `for i = 10, 0, -2 { ... }`
> - **Generalized Table Iteration:** `for k, v in tbl { ... }` (วน table ได้ตรงๆ ไม่ต้องครอบ `pairs(tbl)`!)
> - **Ordered Array Iteration:** `for i, v in ipairs(arr) { ... }` หรือใช้ numeric `for i = 0, #arr - 1`
> - **Custom Iterator:** `for item in my_generator() { ... }` หรือผ่าน `__iter` metamethod (ดู [[13-Runtime-Debugging-and-Optimization]])
