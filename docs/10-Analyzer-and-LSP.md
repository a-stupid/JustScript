---
title: 10 — Static Analyzer & LSP (just-ls)
aliases:
  - Static Analyzer
  - LSP
  - just-ls
  - Shape Inference
tags:
  - justscript
  - analyzer
  - lsp
  - tooling
  - cst
  - hir
  - incremental
created: 2026-12-25
status: active
---

# 10 — Static Analyzer & LSP (`just-ls`)

ย้อนกลับ: [[09-Roadmap]] | หน้าหลัก: [[Home]]

> [!abstract] เป้าหมาย: "รู้ทุกอย่างโดยไม่ต้องเขียน Type"
> แม้ JustScript จะเป็นภาษาที่ **ไม่มี static type annotation** (`Just script. No types.`) แต่เราสามารถสร้าง Static Analyzer (`just check`) และ Language Server (`just-ls`) ที่ฉลาดระดับ **`luau-lsp` / `rust-analyzer` / `Pyright`** ได้ — เข้าใจโครงสร้าง **nested ลึกไม่จำกัด**, **metatable inheritance**, **ค่า return ข้ามฟังก์ชัน**, **control-flow narrowing**, และ **cross-file `require()`** — ด้วยการผสาน **5 เทคนิคสมัยใหม่** เข้าด้วยกันในสถาปัตยกรรมแบบ Multi-Layer

---

## 1. สถาปัตยกรรมแบบ Hybrid 5 ชั้น (ทำไมไม่ใช้แค่ AST อย่างเดียว?)

**AST (Abstract Syntax Tree)** แบบเดิมเหมาะมากสำหรับฝั่ง **Bytecode Compiler / VM** (เร็ว, เบา, ตัดช่องว่างและ comment ทิ้ง) แต่มีข้อจำกัดสำหรับ IDE/LSP เมื่อผู้ใช้กำลังพิมพ์โค้ดค้างกลางบรรทัด (เช่น `player.stats.`) หรือมีโปรเจกต์หลายร้อยไฟล์

JustScript จึงแยก pipeline ออกเป็น **2 เส้นทางที่แชร์ Lexer/Grammar เดียวกัน** โดยฝั่ง Tooling (`just check` / `just-ls`) ผสาน **CST + HIR/CFG + Recursive Shape Graph + Interprocedural Summary + Salsa-style Incremental Query Engine**:

```mermaid
flowchart TD
    SRC["Source (.jus)"] --> LEX["Shared C23 Lexer<br/>(line, col, byte offset)"]

    LEX -->|"Fast Path (Runtime)"| AST["AST in Arena"]
    AST --> VM["Bytecode Compiler -> Stack VM<br/>(just run)"]

    LEX -->|"Smart Path (Tooling)"| CST["Layer 1: Error-Tolerant CST<br/>(Red-Green Tree + Byte Spans)"]
    CST --> HIR["Layer 2: HIR + Control-Flow Graph<br/>(Scopes, Branches, Narrowing)"]
    HIR --> SHAPE["Layer 3: Recursive Shape Graph<br/>(Nested Tables, Metatables, Unions)"]
    SHAPE --> INTER["Layer 4: Interprocedural & Stdlib<br/>(Return Shapes, self, std/* stubs)"]
    INTER --> QUERY["Layer 5: Cross-File Module Graph<br/>+ Incremental Query Cache (Early Cutoff)"]

    QUERY --> CLI["CLI Checker<br/>(just check)"]
    QUERY --> LSP["LSP Server (JSON-RPC)<br/>(just-ls)"]
    LSP --> ED["VS Code / Neovim / Zed / Cursor"]
```

---

## 2. รายละเอียดทั้ง 5 ชั้นที่ผสานกัน

### Layer 1 — Error-Tolerant CST (Red-Green Tree + Byte Spans)
*(แรงบันดาลใจจาก Roslyn C#, `rust-analyzer` / Rowan, และ Biome)*

- **Lossless Tree:** เก็บทุก token รวมถึง whitespace, newline และ comment (รองรับทั้ง LSP, Formatter และ Doc-comment extraction)
- **Exact Byte Spans:** ทุก node เก็บช่วง `[start_offset, end_offset)` เพื่อ map กลับไปหา `(line, character)` ของ cursor ได้แม่นยำ 100%
- **Error Recovery (ไม่หยุดเมื่อโค้ดไม่สมบูรณ์):**
  - เมื่อผู้ใช้พิมพ์ค้าง เช่น `player.stats.` หรือ `vec:` parser จะสร้างโหนดพิเศษ `EXPR_INCOMPLETE_MEMBER(obj = player.stats, op = '.')` แทนที่จะโยนทั้งไฟล์ทิ้ง แล้ว recover ข้ามไป parse บรรทัดถัดไปต่อได้ทันที
- **Structural Sharing (Green/Red):**
  - **Green Node** (immutable, เก็บความกว้าง `text_len` ไม่เก็บตำแหน่งจริง) → แชร์ข้าม revision ได้เมื่อแก้โค้ดแค่บางบรรทัด
  - **Red Node** (wrapper ชั่วคราวที่มี `parent` pointer + absolute `offset`) → ใช้เดินขึ้น/ลงหา scope รอบ cursor

---

### Layer 2 — HIR (High-Level IR) + Control-Flow Graph (CFG)
*(แรงบันดาลใจจาก Luau, TypeScript, และ Pyright)*

แปลง CST ให้เป็นโครงสร้างที่วิเคราะห์การไหลของข้อมูลได้ง่าย:
- **Desugaring:** ลดรูป syntax เช่น `function Vec:dot(o)` → `Vec.dot = function(self, o)`, `a?.b ?? c`, `match`, `for-in` ให้อยู่ในรูปพื้นฐานเดียวกัน
- **Basic Blocks & CFG Edges:** แยกเส้นทาง `then` / `else` / `loop` / `early return` เพื่อให้รู้สถานะของตัวแปร **ณ จุดที่ cursor อยู่** (Flow-Sensitive)
- **Control-Flow Narrowing:**
  ```js
  // ก่อน if: user มี shape = { name: string, profile: { bio: string } | nil } | nil
  if (user != nil) {
      // ข้างใน block นี้: ตัด nil ออก -> user เป็น { name: string, ... }
      if (user.profile != nil) {
          print(user.profile.bio) // รู้ทันทีว่า bio: string ไม่ฟ้อง warning
      }
  }

  if (typeof(v) == "Vec2") {
      v:dot(other) // narrow v เป็น shape Vec2 อัตโนมัติ!
  }
  ```

---

### Layer 3 — Recursive Structural Shape Graph *(หัวใจของ Nested โดยไม่มี Type)*

แทนที่จะเก็บ field แค่ชั้นเดียว (เช่น `char** fields`) เราเก็บเป็น **Arena ของ `JustShape`** ที่อ้างอิงกันเองด้วย `ShapeId` (`uint32_t`) ทำให้รองรับ **nested ลึกไม่จำกัดชั้น** และ **cyclic/self-referential tables** โดยไม่ค้าง:

```c
typedef uint32_t JustShapeId;

typedef enum : uint8_t {
    SHAPE_UNKNOWN = 0,  // ยังไม่รู้ / dynamic
    SHAPE_NIL,
    SHAPE_BOOL,
    SHAPE_NUMBER,
    SHAPE_STRING,
    SHAPE_TABLE,        // { fields[], array_elem, metatable, is_readonly, type_name }
    SHAPE_FUNCTION,     // (params[], is_variadic) -> return_shape
    SHAPE_UNION,        // ShapeA | ShapeB | ...
    SHAPE_PARAM_REF,    // อ้างอิงพารามิเตอร์ที่ i (สำหรับ call-site instantiation)
} JustShapeKind;
```

#### สิ่งที่ Shape Graph ทำได้โดยไม่ต้องมี Type Annotation:
1. **Arbitrary-Depth Nested Tables:**
   ```js
   game := {
       world: {
           players: [
               { name: "Hero", stats: { hp: 100, buffs: [{ id: "haste", sec: 5 }] } }
           ]
       }
   }
   // เดินตาม ShapeId: game -> world -> players (array_elem) -> stats -> buffs (array_elem)
   // พิมพ์ game.world.players[0].stats.buffs[0].  --> แนะนำ: id (string), sec (number)!
   ```
2. **Array Element Merging:**
   - ทุกสมาชิกใน `[a, b, c]` หรือ `arr[i] = item` จะ merge เข้า `array_elem` ของ `SHAPE_TABLE` (ถ้าโครงสร้างต่างกันจะกลายเป็น `SHAPE_UNION`)
   - ทำให้ `for _, item in ipairs(items) { item. }` แนะนำ field ของ `item` ได้ทันที
3. **Mutation & Incremental Shape Refinement:**
   - เมื่อเจอ `cfg := {}` แล้วบรรทัดถัดมาเขียน `cfg.host = "localhost"` และ `cfg.port = 8080` → analyzer เพิ่ม field เข้า `SHAPE_TABLE` ของ `cfg` แบบสะสม (flow-sensitive)
4. **Metatable `__index` Chain & `self` Injection:**
   - เมื่อเจอ `setmetatable(t, mt)` จะผูก `t.metatable = shape(mt)` และตาม `mt.__index` ได้หลายชั้น (`Boss -> Enemy -> Entity`)
   - เมื่อเจอ `function Enemy:take_damage(dmg)` จะ auto-inject shape ของ `Enemy` ให้ตัวแปร `self` ภายใน body ทำให้พิมพ์ `self.` แล้วขึ้นครบทั้ง fields และ methods ของ parent
   - แยก completion ชัดเจน: พิมพ์ `.` แนะนำ fields + static functions; พิมพ์ `:` แนะนำ methods ที่รับ `self`

---

### Layer 4 — Interprocedural Inference & Built-in Stubs

1. **Function Return-Shape Summary:**
   - ทุกฟังก์ชันจะสรุป `return_shape` จากการ union ของทุก `return` statement ในฟังก์ชันนั้น
   - **ตัวอย่าง Constructor / Factory:**
     ```js
     function make_player(name) {
         return setmetatable({ name: name, stats: { hp: 100 } }, PlayerMT)
     }
     p := make_player("A")
     p.stats.  // <-- รู้ทันทีว่ามี hp: number
     p:        // <-- รู้ methods ทั้งหมดจาก PlayerMT.__index!
     ```
2. **Lightweight Call-Site Instantiation (Polymorphism ไม่มี Generic Syntax):**
   - ถ้าฟังก์ชันคืนค่าพารามิเตอร์เดิม (เช่น `function clone(x) { return x }` หรือ `table.clone(t)`) จะเก็บ `return_shape = SHAPE_PARAM_REF(0)`
   - ตอนเรียก `copy := table.clone(player)` analyzer จะแทนที่ `SHAPE_PARAM_REF(0)` ด้วย shape ของ `player` ทันที → `copy` ได้ shape nested เหมือน `player` ทุกประการ!
3. **Built-in `std/*` & Primitive Method Stubs:**
   - ฝัง built-in `JustShape` สำหรับ `std/math`, `std/string`, `std/table`, `std/io`, `std/os`, `std/json`, `std/coroutine`, `std/task`, `std/debug` และ Primitive Methods (`string_mt`, `number_mt`)
   - พิมพ์ `"hello":` → แนะนำ `upper`, `lower`, `split`, `replace`, `trim`, ... พร้อมพารามิเตอร์ทันที

---

### Layer 5 — Cross-File Module Graph + Salsa-Style Incremental Query Engine

เพื่อให้โปรเจกต์ขนาดใหญ่ตอบสนองในระดับ **< 10 ms** ต่อการกดคีย์ 1 ครั้ง:

```mermaid
flowchart LR
    EDIT["แก้ไฟล์ vec.jus"] --> Q1["Query: parse_cst(vec.jus)"]
    Q1 --> Q2["Query: module_exports(vec.jus)"]
    Q2 --> HASH{"exports_hash<br/>เปลี่ยนหรือไม่?"}
    HASH -- "ไม่เปลี่ยน (Early Cutoff!)" --> SKIP["ไม่ต้อง re-analyze ไฟล์อื่นเลย"]
    HASH -- "เปลี่ยน" --> DEP["Re-analyze เฉพาะไฟล์ที่<br/>require('./vec')"]
```

- **Module Resolution ตามกฎ [[07-Module-System-and-Require]]:**
  - `require("std/...")` → ดึง built-in stub shape
  - `require("self/...")` → ตามไปอ่าน `<root>/<path>/init.jus`
  - `require("./...")` / `require("../...")` → ตามไฟล์ relative
  - `require("pkg")` → ตามแพ็กเกจในโฟลเดอร์ packages
- **Export Summary (`public` table + explicit `return`):**
  - แต่ละไฟล์สรุป `public` exports เป็น `JustShapeId` 1 ก้อน + `uint64_t exports_hash`
  - ถ้าแก้โค้ดภายในฟังก์ชันโดยที่ signature/shape ของ `public` exports ไม่เปลี่ยน → **Early Cutoff** หยุดการ re-analyze ทันที ไม่ลามไปไฟล์อื่น
- **Workspace-wide Features:**
  - **Go to Definition** ข้ามไฟล์ผ่าน `require()`
  - **Find References / Safe Rename** ตาม lexical scope + module graph (ไม่ชนตัวแปรชื่อซ้ำคนละ scope)

---

## 3. ตัวอย่างการทำงานร่วมกันทั้ง 5 ชั้น (End-to-End Trace)

สมมติผู้ใช้กำลังพิมพ์บรรทัดสุดท้ายใน `game.jus`:

```js
// vec.jus
public const function Vec(x, y) {
    return setmetatable({ x: x, y: y }, vec_mt)
}

// game.jus
vec := require("./vec")
entities := [
    { id: 1, pos: vec.Vec(10, 20) }
]
for _, e in ipairs(entities) {
    if (e.pos != nil) {
        e.pos. // <--- cursor อยู่ตรงนี้!
    }
}
```

1. **Layer 1 (CST):** Recover จาก `e.pos.` สร้าง `EXPR_INCOMPLETE_MEMBER(obj = e.pos, op = '.')` พร้อม byte span ของไฟล์ทั้งหมด
2. **Layer 5 (Module Graph):** ดึง cached `module_exports("vec.jus")` → รู้ว่า `vec.Vec` เป็น `SHAPE_FUNCTION` ที่คืนค่า `SHAPE_TABLE { x, y, metatable: vec_mt }`
3. **Layer 4 (Interprocedural):** ประเมิน `vec.Vec(10, 20)` → ได้ shape ของ `pos`
4. **Layer 3 (Recursive Shape):** บันทึก `entities.array_elem = { id: number, pos: Vec2 }` → `ipairs(entities)` ให้ `e` มี shape เดียวกับ `entities.array_elem`
5. **Layer 2 (CFG Narrowing):** ภายใน `if (e.pos != nil)` ตัด `nil` ออก → `e.pos` เหลือเป็น `Vec2` ล้วน
6. **LSP Response (< 5 ms):** ส่ง completion `x`, `y` (fields) + methods จาก `vec_mt.__index` กลับไปที่ editor!

---

## 4. สถานะปัจจุบัน & แผนอัปเกรด (`src/tooling/`)

### สร้างเสร็จแล้ว (v1 — Milestone 13 ✅)
- [x] Shared Lexer/Parser frontend ใน [src/tooling/analyzer.c](file:///home/antigravity/a-stupid/JustScript/src/tooling/analyzer.c)
- [x] CLI Static Analyzer: `just check [--root <dir>] <file.jus | dir>...`
- [x] Diagnostics: syntax, `const` reassign, `readonly` table mutate, undefined variable, duplicate `:=`, unused local warning, `require()` path validation
- [x] LSP Server (`build/just-ls` ใน [src/tooling/lsp_main.c](file:///home/antigravity/a-stupid/JustScript/src/tooling/lsp_main.c)): JSON-RPC 2.0 over stdio รองรับ `initialize`, `didOpen`/`didChange` + `publishDiagnostics`, `hover`, `definition`, `completion` (1-level fields + metatable), `shutdown`/`exit`

### แผนอัปเกรดสู่ Full 5-Layer Engine (v2 — Milestone 14)
- [x] **Phase A — Error-Tolerant Parsing:** `just_parse_tolerant()` + error recovery (`EXPR_INCOMPLETE_MEMBER`, `EXPR_ERROR`)
- [x] **Phase B — Recursive `JustShape` Arena:** [src/tooling/shape.c](file:///home/antigravity/a-stupid/JustScript/src/tooling/shape.c) (`JustShapeId` graph, nested tables, `array_elem`, `SHAPE_UNION`, `__index` chain, `self` injection)
- [x] **Phase C — Interprocedural & CFG Narrowing:** return-shape inference, `param_return_index` call-site instantiation, `if (x != nil)` narrowing, และ built-in `std/*` + primitive stubs
- [x] **Phase D — Cross-File Module Graph & Early-Cutoff Fingerprint:** cross-file `require()` shape import, `exports_hash`, และ cross-file Go-to-Definition
- [x] **Phase E — Editor Integration:** Tree-sitter grammar (`editors/tree-sitter-justscript/`), VS Code extension (`editors/vscode-justscript/`), `make vsix`, และ `make install`
