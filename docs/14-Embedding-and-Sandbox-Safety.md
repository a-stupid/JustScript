---
title: 14 — Embedding C API & Sandbox Safety
aliases:
  - Embedding API
  - Sandbox
  - Safety
  - C API
tags:
  - justscript
  - embedding
  - sandbox
  - safety
  - c-api
  - security
created: 2026-12-25
status: draft
---

# 14 — Embedding C API & Sandbox Safety

ย้อนกลับ: [[13-Runtime-Debugging-and-Optimization]] | หน้าหลัก: [[Home]]

> [!abstract] ปรัชญาการ Embed ของ JustScript
> 1. **ใช้ง่ายกว่า Lua C API อย่างชัดเจน** — ไม่ต้องมานั่งนับ stack index (`-1`, `-2`, `-3`) หรือ `lua_pop()` ให้พลาดจน stack พัง ใช้ **Value/Handle API** ที่ตรงไปตรงมาและปลอดภัยกับ GC
> 2. **Sandbox & Safety เป็น First-Class** — ปิดสิทธิ์อันตรายโดยค่าเริ่มต้น (Deny-by-default) พร้อมตัวกัน **Infinite Loop, OOM, String/Table Bomb, Fork Bomb** และ **ห้ามทำโปรเซส Host crash**

---

## 1. เปรียบเทียบความง่าย: Lua C API vs JustScript C API

### ตัวอย่าง: อ่านฟิลด์จาก table แล้วเรียกฟังก์ชันสคริปต์

````carousel
```c
// ❌ Lua C API: ต้องคอยจำ stack index (-1, -2) และ pop ให้ครบทุกรอบ
lua_getglobal(L, "Player");          // stack: [Player]
lua_getfield(L, -1, "on_damage");    // stack: [Player, on_damage]
lua_pushvalue(L, -2);                // stack: [Player, on_damage, Player]
lua_pushnumber(L, 25);               // stack: [Player, on_damage, Player, 25]
if (lua_pcall(L, 2, 1, 0) != 0) {
    fprintf(stderr, "%s\n", lua_tostring(L, -1));
    lua_pop(L, 2); // พลาดเลขเดียว stack รั่วทันที!
    return;
}
double hp = lua_tonumber(L, -1);
lua_pop(L, 2);
```
<!-- slide -->
```c
// ✅ JustScript Embedding API: ตรงไปตรงมา ไม่ต้องนับ stack index เลย!
JustValue player = just_get_global(vm, "Player");
JustCallResult r = just_call_method(
    vm, player, "on_damage",
    1, (JustValue[]){ just_num(25) }
);
if (!r.ok) {
    fprintf(stderr, "%s\n", r.error);
    return;
}
double hp = just_as_num(r.value, 0.0);
```
````

---

## 2. Public Embedding C API (`include/justscript.h`)

ออกแบบ header กลางเพียงไฟล์เดียวสำหรับ Host Application (C23 / C++20 compatible):

### 2.1 Lifecycle & Configuration

```c
typedef struct {
    // --- Capability Sandbox (Deny-by-default เมื่อใช้ just_config_sandbox()) ---
    bool allow_io;           // เปิด/ปิด std/io (filesystem)
    bool allow_os_env;       // เปิด/ปิด os.getenv & os.exit (os.clock เปิดเสมอ)
    bool allow_require_fs;   // เปิด/ปิดการอ่านไฟล์จาก disk ใน require()
    bool readonly_builtins;  // ล็อก builtins & std/* (Luau safeenv-style)
    const char* project_root;

    // --- Execution Safety Limits (0 = ไม่จำกัด) ---
    uint64_t max_instructions;   // งบคำสั่งสูงสุด (กัน while(true) {})
    double   timeout_seconds;    // เวลาสูงสุดต่อการรัน 1 ครั้ง (wall-clock)
    size_t   max_memory_bytes;   // เพดาน RAM สูงสุดของ VM นี้
    size_t   max_string_length;  // กัน string bomb (`s = s .. s`)
    size_t   max_table_entries;  // กัน table bomb
    size_t   max_call_depth;     // เพดาน recursion (default: 256)
    size_t   max_tasks;          // เพดาน task.spawn/defer/delay ใน scheduler
    double   max_wait_seconds;   // เพดาน task.wait ต่อครั้ง

    // --- Host Callbacks ---
    void (*on_print)(void* userdata, const char* text, size_t len);
    bool (*on_require)(void* userdata, const char* specifier, char** out_source);
    void* userdata;
} JustVMConfig;

// Preset สำเร็จรูป 2 โหมด
JustVMConfig just_config_default(void);  // สำหรับ CLI / trusted scripts
JustVMConfig just_config_sandbox(void);  // สำหรับ embedded / untrusted scripts

JustVM* just_open(const JustVMConfig* config);
void    just_close(JustVM* vm);

// สั่งหยุดสคริปต์จากอีก thread ได้อย่างปลอดภัย (atomic flag)
void    just_interrupt(JustVM* vm);
```

### 2.2 Value, Table และ GC Pinning (ไม่ต้องจัดการ Stack)

```c
// สร้างค่า
JustValue just_nil(void);
JustValue just_bool(bool b);
JustValue just_num(double n);
JustValue just_str(JustVM* vm, const char* cstr);
JustValue just_table(JustVM* vm);

// อ่านค่าแบบปลอดภัยพร้อม default fallback
bool        just_is_nil(JustValue v);
bool        just_as_bool(JustValue v);
double      just_as_num(JustValue v, double fallback);
const char* just_as_str(JustValue v, const char* fallback);

// จัดการ Global และ Table โดยตรง
void      just_set_global(JustVM* vm, const char* name, JustValue value);
JustValue just_get_global(JustVM* vm, const char* name);
bool      just_table_set(JustVM* vm, JustValue tbl, const char* key, JustValue val);
JustValue just_table_get(JustVM* vm, JustValue tbl, const char* key);
bool      just_table_set_index(JustVM* vm, JustValue tbl, int64_t index, JustValue val);
JustValue just_table_get_index(JustVM* vm, JustValue tbl, int64_t index);

// ปักหมุดอ็อบเจกต์ฝั่ง C กัน GC เก็บระหว่างหลายรอบการเรียก
JustRef   just_ref(JustVM* vm, JustValue val);
JustValue just_ref_get(JustVM* vm, JustRef ref);
void      just_unref(JustVM* vm, JustRef ref);
```

### 2.3 ผูกฟังก์ชัน C และเรียกฟังก์ชัน JustScript

```c
// ฝั่ง Host เขียนฟังก์ชันรับ JustCallContext (อ่าน args ด้วย index 0, 1, 2 ตรงๆ!)
static JustStatus native_heal(JustCallContext* ctx) {
    JustValue target = just_arg(ctx, 0);
    double amount    = just_arg_opt_num(ctx, 1, 10.0);
    if (amount < 0) {
        return just_fail(ctx, "heal amount must be >= 0");
    }
    double hp = just_as_num(just_table_get(ctx->vm, target, "hp"), 0.0);
    just_table_set(ctx->vm, target, "hp", just_num(hp + amount));
    return just_ok(ctx, just_num(hp + amount));
}

// ลงทะเบียนใน 1 บรรทัด!
just_bind(vm, "heal", native_heal);

// เรียกฟังก์ชันหรือ method ของ JustScript จาก C
JustCallResult r = just_eval(vm, "return heal({ hp: 50 }, 25)");
JustCallResult m = just_call(vm, fn_val, argc, argv);
JustCallResult k = just_call_method(vm, obj_val, "Fire", argc, argv);
```

### 2.4 Host Objects (`JustUserdata`) แบบ Declarative (1 Struct จบ!)

แทนที่จะต้อง push metatable หลายสิบบรรทัดแบบ Lua:

```c
typedef struct {
    const char* name;                  // ชื่อที่ใช้ใน typeof(obj) เช่น "Entity"
    void (*destructor)(void* ptr);     // เรียกอัตโนมัติใน GC sweep (ปลอดภัยกว่า __gc)
    const JustMethodDef* methods;      // { { "Move", entity_move }, { "Destroy", entity_destroy }, { nullptr, nullptr } }
    const JustMethodDef* metamethods;  // { { "__tostring", entity_str }, { nullptr, nullptr } }
} JustUserdataType;

JustUserdataTypeId entity_type = just_register_type(vm, &ENTITY_TYPE_DEF);
JustValue ent = just_new_userdata(vm, entity_type, my_entity_ptr);
Entity* ptr   = (Entity*)just_check_userdata(ctx, 0, entity_type);
```

---

## 3. สถาปัตยกรรม Sandbox & Safety (4 ชั้นป้องกัน)

```mermaid
flowchart TD
    Host["Host Application (Game / Server / Plugin Host)"] --> Cfg["JustVMConfig (Sandbox Preset)"]
    Cfg --> L1["Layer 1: Capability Sandbox<br/>Deny-by-default std/io, os, path-jail, readonly builtins"]
    L1 --> L2["Layer 2: CPU & Loop Guard<br/>OP_LOOP/OP_CALL fuel + wall-clock deadline + atomic interrupt"]
    L2 --> L3["Layer 3: Memory & Quota Guard<br/>just_reallocate max_bytes + string/table cap + scheduler limit"]
    L3 --> L4["Layer 4: Crash-Free Recovery<br/>ห้าม exit()/abort() — คืน JUST_INTERPRET_OOM / TIMEOUT ให้ Host เสมอ"]
```

### 3.1 Layer 1 — Capability Sandbox & Path Jail
- **`just_config_sandbox()`** ปิด `allow_io`, `allow_os_env`, `allow_require_fs` โดยอัตโนมัติ และเปิด `readonly_builtins = true`
- **Path Traversal Guard:** ถ้าเปิด `allow_require_fs` ใน `src/require/resolver.c` ต้องตรวจว่า `canonical_path` ขึ้นต้นด้วย `canonical(project_root)` เสมอ → ป้องกัน `require("../../../etc/passwd")`
- **Custom `on_require` Hook:** ให้เกมหรือแอปโหลดสคริปต์จาก Virtual FS / Archive / Asset Bundle ได้โดยไม่แตะ disk เลย
- **Safe Environment (`readonly_builtins`):** ล็อก `vm->builtins`, `std/*`, `string_mt`, `number_mt` ด้วย `readonly` + `__metatable = "locked"` ป้องกัน script poisoning ข้ามสคริปต์

### 3.2 Layer 2 — CPU & Infinite-Loop Protection (กันเครื่องค้าง)
| กลไก | ตำแหน่งที่เช็ก | Overhead | กันอะไรได้บ้าง |
|---|---|---|---|
| **Instruction Fuel (`max_instructions`)** | เช็กเฉพาะที่ `OP_LOOP`, `OP_FORLOOP`, `OP_CALL` | ต่ำมาก (< 1–2%) | `while (true) {}`, infinite recursion |
| **Wall-Clock Timeout (`timeout_seconds`)** | เช็กทุกๆ 4,096 loop/call (bitmask `(ticks & 4095) == 0`) | แทบเป็น 0% | งานที่คำนวณหนักนานเกินกำหนด |
| **Async Interrupt (`just_interrupt(vm)`)** | `_Atomic bool interrupt_requested` เช็กพร้อม fuel | แทบเป็น 0% | Host สั่งยกเลิกสคริปต์กลางคันจาก thread อื่น |
| **Scheduler Quotas (`max_tasks`, `max_wait_seconds`)** | ใน `just_vm_task_defer` / `delay` / `wait` | 0% | Fork-bomb `while (true) { task.spawn(...) }` และ `task.wait(1e9)` |

### 3.3 Layer 3 — Memory & Allocation Protection (กัน RAM ระเบิด)
- **Hard Heap Cap (`max_memory_bytes`):**
  - ตรวจใน [`just_reallocate`](file:///home/antigravity/a-stupid/JustScript/src/common/memory.c) ก่อนเรียก `realloc`:
    1. ถ้า `bytes_allocated + delta > max_memory_bytes` → ลองเรียก `just_gc_collect(vm)` ก่อน 1 รอบ
    2. ถ้ายังไม่พอ → ตั้งสถานะ OOM และ abort การรันของ VM นี้ (คืน `JUST_INTERPRET_OOM_ERROR`)
- **String Bomb Guard (`max_string_length`, default sandbox: 4 MB):**
  - ตรวจใน `just_vm_concat_values` และ `string.repeat` ก่อนจอง memory → กัน `s = s .. s` 30 รอบ
- **Table Bomb Guard (`max_table_entries`, default sandbox: 65,536):**
  - ตรวจใน `just_table_map_set` / array grow ก่อนขยายตารางเกินเพดาน

### 3.4 Layer 4 — Crash-Free Host Safety & Separate Bytecode
- **Zero `exit()` / `abort()` ใน Library:** เปลี่ยนทุกจุดที่เรียก `exit(EXIT_FAILURE)` (ใน `memory.c`, `gc.c`, `vm_scheduler.c`) ให้คืน error status กลับไปยัง Host อย่างปลอดภัย (ไม่ให้สคริปต์ตัวเดียวทำให้ทั้งเกมหรือเซิร์ฟเวอร์ดับ)
- **Separate Compile & Run (แบบ Luau):**
  - `just_compile_bytecode(src, &bytecode)` — คอมไพล์เป็น bytecode buffer ล่วงหน้า
  - `just_run_bytecode(vm, bytecode)` — รัน bytecode โดย Host ไม่จำเป็นต้อง link `src/ast/` หรือ `src/compiler/` เข้าไปด้วย
- **Unrecoverable Errors:** `TIMEOUT`, `INSTRUCTION_LIMIT`, `OOM` จะ **ไม่สามารถถูกจับซ่อนไว้ด้วย `pcall`/`xpcall` ได้** (uncatchable) เพื่อไม่ให้สคริปต์ร้ายแอบดัก timeout แล้ววนลูปต่อไม่รู้จบ!
