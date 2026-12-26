#include "stdlib_internal.h"

#include <string.h>

static int std_debug_traceback(JustVM* vm, int arg_count, JustValue* args) {
    const char* msg_cstr = nullptr;
    JustObjString* msg_str = nullptr;
    if (arg_count >= 1 && !JUST_IS_NIL(args[0])) {
        msg_str = just_vm_tostring(vm, args[0]);
        if (msg_str == nullptr) {
            return -1;
        }
        just_vm_gc_push_root(vm, JUST_OBJ(msg_str));
        msg_cstr = msg_str->chars;
    }

    int level = 1;
    if (arg_count >= 2 && !JUST_IS_NIL(args[1])) {
        if (!JUST_IS_NUMBER(args[1])) {
            if (msg_str != nullptr) {
                just_vm_gc_pop_roots(vm, 1);
            }
            just_vm_runtime_error(vm, "debug.traceback: level must be a number.");
            return -1;
        }
        level = (int)JUST_AS_NUMBER(args[1]);
        if (level < 1) {
            level = 1;
        }
    }

    char buf[4096];
    size_t len = just_vm_format_traceback_buf(vm->current_thread, msg_cstr, level, buf, sizeof(buf));
    JustObjString* result = just_string_copy(&vm->heap, buf, len);
    if (msg_str != nullptr) {
        just_vm_gc_pop_roots(vm, 1);
    }
    just_vm_push(vm, JUST_OBJ(result));
    return 1;
}

static int std_debug_info(JustVM* vm, int arg_count, JustValue* args) {
    int level = 1;
    if (arg_count >= 1 && !JUST_IS_NIL(args[0])) {
        if (!JUST_IS_NUMBER(args[0])) {
            just_vm_runtime_error(vm, "debug.info: level must be a number.");
            return -1;
        }
        level = (int)JUST_AS_NUMBER(args[0]);
    }

    JustObjThread* t = vm->current_thread;
    if (t == nullptr || level < 1 || (size_t)level > t->frame_count) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }

    size_t idx = t->frame_count - (size_t)level;
    const JustCallFrame* frame = &t->frames[idx];
    const JustObjFunction* fn = frame->closure != nullptr ? frame->closure->function : nullptr;

    vm->heap.gc_suppress_depth++;
    JustObjTable* info = just_table_new(&vm->heap);

    const char* name_cstr = "<anonymous>";
    if (fn != nullptr && fn->name != nullptr) {
        name_cstr = fn->name->chars;
    } else if (idx == 0) {
        name_cstr = "<script>";
    }

    const char* source_cstr = (fn != nullptr && fn->source_name != nullptr)
        ? fn->source_name->chars
        : "<script>";

    int line = just_vm_frame_line(frame);
    double arity = fn != nullptr ? (double)fn->arity : 0.0;

    (void)just_table_rawset(
        &vm->heap, info,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "name")),
        JUST_OBJ(just_string_from_cstr(&vm->heap, name_cstr))
    );
    (void)just_table_rawset(
        &vm->heap, info,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "source")),
        JUST_OBJ(just_string_from_cstr(&vm->heap, source_cstr))
    );
    (void)just_table_rawset(
        &vm->heap, info,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "line")),
        JUST_NUMBER((double)line)
    );
    (void)just_table_rawset(
        &vm->heap, info,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "arity")),
        JUST_NUMBER(arity)
    );

    just_vm_push(vm, JUST_OBJ(info));
    vm->heap.gc_suppress_depth--;
    return 1;
}

static int std_debug_getmetatable(JustVM* vm, int arg_count, JustValue* args) {
    if (arg_count < 1) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    JustObjTable* mt = nullptr;
    if (JUST_IS_TABLE(args[0])) {
        mt = just_table_get_metatable(JUST_AS_TABLE(args[0]));
    } else if (JUST_IS_USERDATA(args[0])) {
        mt = JUST_AS_USERDATA(args[0])->metatable;
    } else if (JUST_IS_STRING(args[0])) {
        mt = vm->string_mt;
    } else if (JUST_IS_NUMBER(args[0])) {
        mt = vm->number_mt;
    }
    if (mt == nullptr) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    just_vm_push(vm, JUST_OBJ(mt));
    return 1;
}

static int std_debug_memory(JustVM* vm, [[maybe_unused]] int arg_count, [[maybe_unused]] JustValue* args) {
    vm->heap.gc_suppress_depth++;
    JustObjTable* mem = just_table_new(&vm->heap);
    (void)just_table_rawset(
        &vm->heap, mem,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "bytes_allocated")),
        JUST_NUMBER((double)vm->heap.bytes_allocated)
    );
    (void)just_table_rawset(
        &vm->heap, mem,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "next_gc")),
        JUST_NUMBER((double)vm->heap.next_gc)
    );
    (void)just_table_rawset(
        &vm->heap, mem,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "collections")),
        JUST_NUMBER((double)vm->heap.gc_collections)
    );
    (void)just_table_rawset(
        &vm->heap, mem,
        JUST_OBJ(just_string_from_cstr(&vm->heap, "live_strings")),
        JUST_NUMBER((double)vm->heap.strings.live_count)
    );
    just_vm_push(vm, JUST_OBJ(mem));
    vm->heap.gc_suppress_depth--;
    return 1;
}

JustObjTable* just_build_std_debug(JustVM* vm) {
    JustObjTable* mod = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, mod, "traceback", std_debug_traceback);
    just_stdlib_set_fn(vm, mod, "info", std_debug_info);
    just_stdlib_set_fn(vm, mod, "getmetatable", std_debug_getmetatable);
    just_stdlib_set_fn(vm, mod, "memory", std_debug_memory);
    just_table_make_readonly(mod);
    return mod;
}
