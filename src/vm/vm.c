#include "vm_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "compiler.h"
#include "gc.h"
#include "parser.h"

static void vm_gc_callback([[maybe_unused]] JustHeap* heap, void* userdata) {
    just_gc_collect((JustVM*)userdata);
}

void just_vm_gc_push_root(JustVM* vm, JustValue value) {
    if (vm->temp_root_count < JUST_TEMP_ROOTS_MAX) {
        vm->temp_roots[vm->temp_root_count++] = value;
    }
}

void just_vm_gc_pop_roots(JustVM* vm, size_t count) {
    if (count >= vm->temp_root_count) {
        vm->temp_root_count = 0;
    } else {
        vm->temp_root_count -= count;
    }
}

JustObjThread* just_vm_thread_alloc(JustHeap* heap) {
    JustObjThread* thread = (JustObjThread*)just_reallocate(heap, nullptr, 0, sizeof(JustObjThread));
    thread->obj.type = JUST_OBJ_THREAD;
    thread->obj.is_marked = false;
    thread->obj.next = heap->objects;
    heap->objects = &thread->obj;

    thread->stack_capacity = JUST_INITIAL_STACK_CAPACITY;
    thread->stack = JUST_ALLOCATE(heap, JustValue, thread->stack_capacity);
    thread->stack_top = thread->stack;
    thread->frame_count = 0;
    thread->open_upvalues = nullptr;
    thread->status = JUST_THREAD_SUSPENDED;
    thread->started = false;
    thread->entry_fn = JUST_NIL();
    thread->yield_expected = 0;
    thread->yield_count = 0;
    return thread;
}

int just_vm_frame_line(const JustCallFrame* frame) {
    if (frame == nullptr || frame->closure == nullptr || frame->closure->function == nullptr) {
        return 1;
    }
    const JustChunk* chunk = &frame->closure->function->chunk;
    if (frame->ip > chunk->code) {
        size_t offset = (size_t)(frame->ip - chunk->code - 1);
        if (offset < chunk->count) {
            return chunk->lines[offset];
        }
    }
    return 1;
}

size_t just_vm_format_traceback_buf(
    const JustObjThread* thread,
    const char* message,
    int start_level,
    char* out_buf,
    size_t out_size
) {
    if (out_buf == nullptr || out_size == 0) {
        return 0;
    }
    size_t pos = 0;
    out_buf[0] = '\0';

    if (message != nullptr) {
        int n = snprintf(out_buf + pos, out_size - pos, "%s\n", message);
        if (n > 0) {
            pos += (size_t)n;
            if (pos >= out_size) {
                pos = out_size - 1;
                return pos;
            }
        }
    }

    int hdr = snprintf(out_buf + pos, out_size - pos, "stack traceback:");
    if (hdr > 0) {
        pos += (size_t)hdr;
        if (pos >= out_size) {
            pos = out_size - 1;
            return pos;
        }
    }

    if (thread == nullptr || thread->frame_count == 0) {
        return pos;
    }

    int skip = start_level > 1 ? start_level - 1 : 0;
    if ((size_t)skip >= thread->frame_count) {
        return pos;
    }

    size_t top_idx = thread->frame_count - 1 - (size_t)skip;
    for (size_t i = top_idx + 1; i > 0; i--) {
        size_t idx = i - 1;
        const JustCallFrame* frame = &thread->frames[idx];
        const JustObjFunction* fn = frame->closure != nullptr ? frame->closure->function : nullptr;
        const char* source = (fn != nullptr && fn->source_name != nullptr)
            ? fn->source_name->chars
            : "<script>";
        int line = just_vm_frame_line(frame);

        int written = 0;
        if (fn != nullptr && fn->name != nullptr) {
            written = snprintf(
                out_buf + pos,
                out_size - pos,
                "\n    %s:%d: in function '%s'",
                source,
                line,
                fn->name->chars
            );
        } else if (idx == 0) {
            written = snprintf(
                out_buf + pos,
                out_size - pos,
                "\n    %s:%d: in <script>",
                source,
                line
            );
        } else {
            written = snprintf(
                out_buf + pos,
                out_size - pos,
                "\n    %s:%d: in <anonymous>",
                source,
                line
            );
        }

        if (written > 0) {
            pos += (size_t)written;
            if (pos >= out_size) {
                pos = out_size - 1;
                break;
            }
        }
    }

    return pos;
}

void just_vm_runtime_error(JustVM* vm, const char* fmt, ...) {
    JustObjThread* t = vm->current_thread;

    char body[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(body, sizeof(body), fmt, args);
    va_end(args);

    char header[600];
    snprintf(header, sizeof(header), "Runtime error: %s", body);
    if (t != nullptr && t->frame_count > 0) {
        (void)just_vm_format_traceback_buf(t, header, 1, vm->error_message, sizeof(vm->error_message));
    } else {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", header);
    }

    if (t != nullptr && vm->pcall_depth == 0) {
        t->stack_top = t->stack;
        t->frame_count = 0;
        t->open_upvalues = nullptr;
    }
}

void just_vm_stack_ensure(JustVM* vm, size_t extra) {
    JustObjThread* t = vm->current_thread;
    size_t count = (size_t)(t->stack_top - t->stack);
    if (count + extra <= t->stack_capacity) {
        return;
    }

    size_t frame_offsets[JUST_FRAMES_MAX];
    for (size_t i = 0; i < t->frame_count; i++) {
        frame_offsets[i] = (size_t)(t->frames[i].slots - t->stack);
    }

    size_t old_cap = t->stack_capacity;
    size_t new_cap = old_cap;
    while (new_cap < count + extra) {
        new_cap = JUST_GROW_CAPACITY(new_cap);
    }

    JustValue* old_stack = t->stack;
    JustValue* new_stack = JUST_GROW_ARRAY(&vm->heap, JustValue, old_stack, old_cap, new_cap);
    t->stack = new_stack;
    t->stack_capacity = new_cap;
    t->stack_top = new_stack + count;

    for (size_t i = 0; i < t->frame_count; i++) {
        t->frames[i].slots = new_stack + frame_offsets[i];
    }
    for (JustObjUpvalue* uv = t->open_upvalues; uv != nullptr; uv = uv->next) {
        size_t offset = (size_t)(uv->location - old_stack);
        uv->location = new_stack + offset;
    }
}

void just_vm_push(JustVM* vm, JustValue value) {
    just_vm_stack_ensure(vm, 1);
    *vm->current_thread->stack_top++ = value;
}

JustObjUpvalue* just_vm_capture_upvalue(JustVM* vm, JustValue* local) {
    JustObjThread* t = vm->current_thread;
    JustObjUpvalue* prev = nullptr;
    JustObjUpvalue* uv = t->open_upvalues;
    while (uv != nullptr && uv->location > local) {
        prev = uv;
        uv = uv->next;
    }

    if (uv != nullptr && uv->location == local) {
        return uv;
    }

    JustObjUpvalue* created = just_upvalue_new(&vm->heap, local);
    created->next = uv;
    if (prev == nullptr) {
        t->open_upvalues = created;
    } else {
        prev->next = created;
    }
    return created;
}

void just_vm_close_upvalues(JustObjThread* t, JustValue* last) {
    while (t->open_upvalues != nullptr && t->open_upvalues->location >= last) {
        JustObjUpvalue* uv = t->open_upvalues;
        uv->closed = *uv->location;
        uv->location = &uv->closed;
        t->open_upvalues = uv->next;
    }
}


void just_vm_reset_exec_budget(JustVM* vm) {
    vm->fatal_error = JUST_INTERPRET_OK;
    vm->heap.oom_triggered = false;
    vm->instruction_count = 0;
    atomic_store_explicit(&vm->interrupt_requested, false, memory_order_relaxed);
    if (vm->timeout_seconds > 0.0) {
        vm->exec_deadline = just_vm_monotonic_seconds() + vm->timeout_seconds;
    } else {
        vm->exec_deadline = 0.0;
    }
}

bool just_vm_check_limits(JustVM* vm) {
    if (vm->fatal_error != JUST_INTERPRET_OK) {
        return false;
    }
    if (vm->heap.oom_triggered) {
        vm->fatal_error = JUST_INTERPRET_OOM_ERROR;
        just_vm_runtime_error(vm, "Memory limit exceeded (max %zu bytes).", vm->heap.max_memory_bytes);
        return false;
    }
    if (atomic_load_explicit(&vm->interrupt_requested, memory_order_relaxed)) {
        vm->fatal_error = JUST_INTERPRET_INTERRUPTED;
        just_vm_runtime_error(vm, "Execution interrupted by host.");
        return false;
    }
    vm->instruction_count++;
    if (vm->max_instructions > 0 && vm->instruction_count > vm->max_instructions) {
        vm->fatal_error = JUST_INTERPRET_TIMEOUT_ERROR;
        just_vm_runtime_error(vm, "Instruction limit exceeded (max %llu).", (unsigned long long)vm->max_instructions);
        return false;
    }
    if (vm->timeout_seconds > 0.0 && (vm->instruction_count & 4095u) == 0) {
        if (just_vm_monotonic_seconds() > vm->exec_deadline) {
            vm->fatal_error = JUST_INTERPRET_TIMEOUT_ERROR;
            just_vm_runtime_error(vm, "Execution timeout exceeded (%.3gs).", vm->timeout_seconds);
            return false;
        }
    }
    return true;
}

bool just_vm_check_table_cap(JustVM* vm, const JustObjTable* tbl) {
    if (vm->max_table_entries > 0 && just_table_total_live(tbl) >= vm->max_table_entries) {
        just_vm_runtime_error(vm, "Table entry limit exceeded (max %zu entries).", vm->max_table_entries);
        return false;
    }
    return true;
}

bool just_vm_check_string_cap(JustVM* vm, size_t length) {
    if (vm->max_string_length > 0 && length > vm->max_string_length) {
        just_vm_runtime_error(vm, "String length limit exceeded (max %zu bytes).", vm->max_string_length);
        return false;
    }
    return true;
}

static bool push_closure_frame(JustVM* vm, JustObjClosure* closure, uint8_t arity, uint8_t expected_results) {
    JustObjThread* t = vm->current_thread;
    size_t limit = (vm->max_call_depth > 0 && vm->max_call_depth < JUST_FRAMES_MAX)
        ? vm->max_call_depth
        : JUST_FRAMES_MAX;
    if (t->frame_count >= limit) {
        just_vm_runtime_error(vm, "Stack overflow (max call depth %zu).", limit);
        return false;
    }
    JustCallFrame* frame = &t->frames[t->frame_count++];
    frame->closure = closure;
    frame->ip = closure->function->chunk.code;
    frame->slots = t->stack_top - arity - 1;
    frame->expected_results = expected_results;
    return true;
}

bool just_vm_call_closure(JustVM* vm, JustObjClosure* closure, uint8_t arg_count, uint8_t expected_results) {
    JustObjThread* t = vm->current_thread;
    size_t limit = (vm->max_call_depth > 0 && vm->max_call_depth < JUST_FRAMES_MAX)
        ? vm->max_call_depth
        : JUST_FRAMES_MAX;
    if (t->frame_count >= limit) {
        just_vm_runtime_error(vm, "Stack overflow (max call depth %zu).", limit);
        return false;
    }

    uint8_t arity = closure->function->arity;
    if (closure->function->is_variadic) {
        uint8_t fixed = (uint8_t)(arity > 0 ? arity - 1 : 0);
        vm->heap.gc_suppress_depth++;
        JustObjTable* rest = just_table_new(&vm->heap);
        if (arg_count > fixed) {
            uint8_t extra_n = (uint8_t)(arg_count - fixed);
            JustValue* extra_base = t->stack_top - extra_n;
            for (uint8_t i = 0; i < extra_n; i++) {
                (void)just_table_rawset(&vm->heap, rest, JUST_NUMBER((double)i), extra_base[i]);
            }
            t->stack_top -= extra_n;
        } else if (arg_count < fixed) {
            just_vm_stack_ensure(vm, (size_t)(fixed - arg_count + 1));
            for (uint8_t i = arg_count; i < fixed; i++) {
                *t->stack_top++ = JUST_NIL();
            }
        }
        just_vm_stack_ensure(vm, 1);
        *t->stack_top++ = JUST_OBJ(rest);
        vm->heap.gc_suppress_depth--;
        return push_closure_frame(vm, closure, arity, expected_results);
    }

    if (arg_count < arity) {
        just_vm_stack_ensure(vm, (size_t)(arity - arg_count));
        for (uint8_t i = arg_count; i < arity; i++) {
            *t->stack_top++ = JUST_NIL();
        }
    } else if (arg_count > arity) {
        t->stack_top -= (arg_count - arity);
    }

    return push_closure_frame(vm, closure, arity, expected_results);
}

bool just_vm_call_value_depth(JustVM* vm, JustValue callee, uint8_t arg_count, uint8_t expected_results, int depth) {
    if (depth > JUST_MAX_METATABLE_DEPTH) {
        just_vm_runtime_error(vm, "__call metatable chain too deep (max %d).", JUST_MAX_METATABLE_DEPTH);
        return false;
    }

    JustObjThread* t = vm->current_thread;
    if (JUST_IS_OBJ(callee)) {
        switch (JUST_OBJ_TYPE(callee)) {
            case JUST_OBJ_CLOSURE:
                return just_vm_call_closure(vm, JUST_AS_CLOSURE(callee), arg_count, expected_results);

            case JUST_OBJ_OVERLOAD: {
                JustObjOverload* ov = JUST_AS_OVERLOAD(callee);
                JustObjClosure* resolved = just_overload_resolve(ov, arg_count);
                if (resolved == nullptr) {
                    just_vm_runtime_error(
                        vm,
                        "No matching overload of '%s' for %u argument(s).",
                        ov->name != nullptr ? ov->name->chars : "fn",
                        (unsigned)arg_count
                    );
                    return false;
                }
                t->stack_top[-1 - (ptrdiff_t)arg_count] = JUST_OBJ(resolved);
                return just_vm_call_closure(vm, resolved, arg_count, expected_results);
            }

            case JUST_OBJ_NATIVE: {
                JustObjNative* nat = JUST_AS_NATIVE(callee);
                size_t base_offset = (size_t)((t->stack_top - arg_count - 1) - t->stack);
                int ret_count = nat->host_trampoline != nullptr
                    ? nat->host_trampoline(vm, nat->host_fn, (int)arg_count, t->stack_top - arg_count)
                    : nat->function(vm, (int)arg_count, t->stack_top - arg_count);
                if (vm->yield_requested) {
                    t->yield_expected = expected_results;
                    t->stack_top = t->stack + base_offset;
                    return true;
                }
                if (ret_count < 0) {
                    return false;
                }
                // Re-fetch stack pointers in case native pushed values and grew the stack.
                JustValue* ret_base = t->stack_top - ret_count;
                JustValue temp[32];
                int copy_n = ret_count < (int)expected_results ? ret_count : (int)expected_results;
                if (copy_n > 32) copy_n = 32;
                for (int i = 0; i < copy_n; i++) {
                    temp[i] = ret_base[i];
                }
                t->stack_top = t->stack + base_offset;
                for (uint8_t i = 0; i < expected_results; i++) {
                    just_vm_push(vm, (int)i < copy_n ? temp[i] : JUST_NIL());
                }
                return true;
            }

            case JUST_OBJ_TABLE:
            case JUST_OBJ_USERDATA: {
                JustValue mm = JUST_NIL();
                if (just_vm_get_mm(vm, callee, JUST_MM_CALL, &mm)) {
                    // Transform [callee, a0..a_{n-1}] -> [mm, callee, a0..a_{n-1}]
                    just_vm_stack_ensure(vm, 1);
                    JustValue* base = t->stack_top - arg_count - 1;
                    memmove(base + 1, base, sizeof(JustValue) * (size_t)(arg_count + 1));
                    base[0] = mm;
                    t->stack_top++;
                    return just_vm_call_value_depth(vm, mm, (uint8_t)(arg_count + 1), expected_results, depth + 1);
                }
                break;
            }

            default:
                break;
        }
    }

    JustObjString* tname = just_vm_typeof(vm, callee);
    just_vm_runtime_error(vm, "Attempt to call a %s value.", tname->chars);
    return false;
}

bool just_vm_call_value_named_depth(
    JustVM* vm,
    JustValue callee,
    uint8_t pos_count,
    uint8_t named_count,
    uint8_t expected_results,
    int depth
) {
    if (depth > JUST_MAX_METATABLE_DEPTH) {
        just_vm_runtime_error(vm, "__call metatable chain too deep (max %d).", JUST_MAX_METATABLE_DEPTH);
        return false;
    }

    JustObjThread* t = vm->current_thread;
    size_t total_slots = (size_t)pos_count + 2u * (size_t)named_count;

    if (JUST_IS_OBJ(callee)) {
        switch (JUST_OBJ_TYPE(callee)) {
            case JUST_OBJ_CLOSURE: {
                JustObjClosure* closure = JUST_AS_CLOSURE(callee);
                JustObjFunction* fn = closure->function;
                uint8_t arity = fn->arity;
                uint8_t fixed = fn->is_variadic ? (uint8_t)(arity > 0 ? arity - 1 : 0) : arity;

                JustValue resolved[256];
                bool assigned[256] = {0};
                for (uint8_t i = 0; i < arity; i++) {
                    resolved[i] = JUST_NIL();
                }

                JustValue* arg_base = t->stack_top - total_slots;
                uint8_t pos_copy = pos_count < fixed ? pos_count : fixed;
                for (uint8_t i = 0; i < pos_copy; i++) {
                    resolved[i] = arg_base[i];
                    assigned[i] = true;
                }

                JustValue* kv = arg_base + pos_count;
                for (uint8_t k = 0; k < named_count; k++) {
                    JustObjString* key = JUST_AS_STRING(kv[2u * k]);
                    JustValue val = kv[2u * k + 1u];
                    int found = -1;
                    if (fn->param_names != nullptr) {
                        for (uint8_t j = 0; j < fixed; j++) {
                            if (fn->param_names[j] == key) {
                                found = (int)j;
                                break;
                            }
                        }
                    }
                    if (found < 0) {
                        just_vm_runtime_error(
                            vm,
                            "Unknown named argument '%s' for function '%s'.",
                            key->chars,
                            fn->name != nullptr ? fn->name->chars : "anonymous"
                        );
                        return false;
                    }
                    if (assigned[found]) {
                        just_vm_runtime_error(
                            vm,
                            "Parameter '%s' passed both positionally and by name.",
                            key->chars
                        );
                        return false;
                    }
                    resolved[found] = val;
                    assigned[found] = true;
                }

                if (fn->is_variadic) {
                    vm->heap.gc_suppress_depth++;
                    JustObjTable* rest = just_table_new(&vm->heap);
                    if (pos_count > fixed) {
                        uint8_t extra_n = (uint8_t)(pos_count - fixed);
                        for (uint8_t i = 0; i < extra_n; i++) {
                            (void)just_table_rawset(&vm->heap, rest, JUST_NUMBER((double)i), arg_base[fixed + i]);
                        }
                    }
                    resolved[fixed] = JUST_OBJ(rest);
                    if (arity > total_slots) {
                        just_vm_stack_ensure(vm, (size_t)(arity - total_slots));
                        arg_base = t->stack_top - total_slots;
                    }
                    for (uint8_t i = 0; i < arity; i++) {
                        arg_base[i] = resolved[i];
                    }
                    t->stack_top = arg_base + arity;
                    vm->heap.gc_suppress_depth--;
                    return push_closure_frame(vm, closure, arity, expected_results);
                }

                if (arity > total_slots) {
                    just_vm_stack_ensure(vm, (size_t)(arity - total_slots));
                    arg_base = t->stack_top - total_slots;
                }
                for (uint8_t i = 0; i < arity; i++) {
                    arg_base[i] = resolved[i];
                }
                t->stack_top = arg_base + arity;
                return push_closure_frame(vm, closure, arity, expected_results);
            }

            case JUST_OBJ_OVERLOAD:
                just_vm_runtime_error(
                    vm,
                    "Named arguments are not supported on 'overload' function '%s' (arity-only).",
                    JUST_AS_OVERLOAD(callee)->name != nullptr ? JUST_AS_OVERLOAD(callee)->name->chars : "fn"
                );
                return false;

            case JUST_OBJ_TABLE: {
                JustValue mm = JUST_NIL();
                if (just_vm_get_mm(vm, callee, JUST_MM_CALL, &mm)) {
                    just_vm_gc_push_root(vm, mm);
                    just_vm_stack_ensure(vm, 1);
                    just_vm_gc_pop_roots(vm, 1);
                    JustValue* base = t->stack_top - total_slots - 1;
                    memmove(base + 1, base, sizeof(JustValue) * (total_slots + 1));
                    base[0] = mm;
                    t->stack_top++;
                    return just_vm_call_value_named_depth(
                        vm, mm, (uint8_t)(pos_count + 1), named_count, expected_results, depth + 1
                    );
                }
                break;
            }

            case JUST_OBJ_NATIVE:
                just_vm_runtime_error(vm, "Named arguments are not supported for native functions.");
                return false;

            default:
                break;
        }
    }

    JustObjString* tname = just_vm_typeof(vm, callee);
    just_vm_runtime_error(vm, "Attempt to call a %s value.", tname->chars);
    return false;
}

bool just_vm_call_sync(
    JustVM* vm,
    JustValue callee,
    uint8_t arg_count,
    const JustValue* args,
    JustValue* out_result
) {
    JustObjThread* t = vm->current_thread;
    size_t base_frames = t->frame_count;

    just_vm_push(vm, callee);
    for (uint8_t i = 0; i < arg_count; i++) {
        just_vm_push(vm, args[i]);
    }

    if (!just_vm_call_value_depth(vm, callee, arg_count, 1, 0)) {
        return false;
    }

    if (t->frame_count == base_frames) {
        // Native call already completed synchronously and pushed 1 result.
        JustValue res = just_vm_stack_pop(t);
        if (out_result != nullptr) {
            *out_result = res;
        }
        return true;
    }

    if (base_frames == 0) {
        JustValue res = JUST_NIL();
        JustInterpretResult status = just_vm_run_until(vm, 0, &res);
        if (status != JUST_INTERPRET_OK) {
            return false;
        }
        if (out_result != nullptr) {
            *out_result = res;
        }
        return true;
    }

    JustInterpretResult status = just_vm_run_until(vm, base_frames, nullptr);
    if (status != JUST_INTERPRET_OK) {
        return false;
    }

    JustValue res = just_vm_stack_pop(t);
    if (out_result != nullptr) {
        *out_result = res;
    }
    return true;
}


void just_vm_set_project_root(JustVM* vm, const char* root_dir) {
    vm->heap.gc_suppress_depth++;
    vm->project_root = just_string_from_cstr(&vm->heap, root_dir != nullptr ? root_dir : ".");
    vm->heap.gc_suppress_depth--;
}

void just_vm_set_args(JustVM* vm, int argc, char** argv) {
    vm->heap.gc_suppress_depth++;
    JustObjTable* arr = just_table_new(&vm->heap);
    for (int i = 0; i < argc; i++) {
        JustObjString* s = just_string_from_cstr(&vm->heap, argv[i] != nullptr ? argv[i] : "");
        (void)just_table_rawset(&vm->heap, arr, JUST_NUMBER((double)i), JUST_OBJ(s));
    }
    just_table_make_readonly(arr);
    vm->cli_args = arr;
    vm->heap.gc_suppress_depth--;
}

void just_vm_define_native(JustVM* vm, const char* name, JustNativeFn function) {
    vm->heap.gc_suppress_depth++;
    JustObjString* name_str = just_string_from_cstr(&vm->heap, name);
    JustObjNative* native = just_native_new(&vm->heap, function, name_str);
    (void)just_table_map_set_keep_nil(&vm->heap, &vm->builtins->entries, JUST_OBJ(name_str), JUST_OBJ(native));
    vm->heap.gc_suppress_depth--;
}

static uint64_t splitmix64_next(uint64_t* x) {
    uint64_t z = (*x += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

void just_vm_init(JustVM* vm) {
    just_heap_init(&vm->heap);
    vm->heap.gc_suppress_depth++;

    vm->main_thread = just_vm_thread_alloc(&vm->heap);
    vm->main_thread->status = JUST_THREAD_RUNNING;
    vm->main_thread->started = true;
    vm->current_thread = vm->main_thread;
    vm->builtins = just_table_new(&vm->heap);
    vm->module_env = just_table_new(&vm->heap);
    vm->module_exports = just_table_new(&vm->heap);
    vm->modules = just_table_new(&vm->heap);
    vm->loading_sentinel = just_table_new(&vm->heap);
    vm->project_root = just_string_from_cstr(&vm->heap, ".");
    vm->enum_mt = nullptr;
    vm->string_mt = nullptr;
    vm->number_mt = nullptr;
    vm->cli_args = just_table_new(&vm->heap);
    just_table_make_readonly(vm->cli_args);
    vm->coro_wrap_mt = nullptr;
    static const char* const mm_names[JUST_MM_COUNT] = {
        [JUST_MM_INDEX]     = "__index",
        [JUST_MM_NEWINDEX]  = "__newindex",
        [JUST_MM_ADD]       = "__add",
        [JUST_MM_SUB]       = "__sub",
        [JUST_MM_MUL]       = "__mul",
        [JUST_MM_DIV]       = "__div",
        [JUST_MM_MOD]       = "__mod",
        [JUST_MM_UNM]       = "__unm",
        [JUST_MM_LEN]       = "__len",
        [JUST_MM_CONCAT]    = "__concat",
        [JUST_MM_BAND]      = "__band",
        [JUST_MM_BOR]       = "__bor",
        [JUST_MM_BXOR]      = "__bxor",
        [JUST_MM_BNOT]      = "__bnot",
        [JUST_MM_SHL]       = "__shl",
        [JUST_MM_SHR]       = "__shr",
        [JUST_MM_EQ]        = "__eq",
        [JUST_MM_LT]        = "__lt",
        [JUST_MM_LE]        = "__le",
        [JUST_MM_CALL]      = "__call",
        [JUST_MM_TOSTRING]  = "__tostring",
        [JUST_MM_TYPE]      = "__type",
        [JUST_MM_ITER]      = "__iter",
        [JUST_MM_METATABLE] = "__metatable",
        [JUST_MM_GC]        = "__gc",
        [JUST_MM_MODE]      = "__mode",
    };
    for (int i = 0; i < JUST_MM_COUNT; i++) {
        vm->mm_keys[i] = just_string_from_cstr(&vm->heap, mm_names[i]);
    }
    vm->gc_key_str = vm->mm_keys[JUST_MM_GC];
    vm->mode_key_str = vm->mm_keys[JUST_MM_MODE];
    uint64_t seed = 0x243f6a8885a308d3ULL;
    for (int i = 0; i < 4; i++) {
        vm->rng_state[i] = splitmix64_next(&seed);
    }
    vm->temp_root_count = 0;
    vm->pcall_depth = 0;
    vm->yield_requested = false;
    vm->fatal_error = JUST_INTERPRET_OK;
    vm->error_value = JUST_NIL();
    vm->error_message[0] = '\0';
    vm->ready_queue = nullptr;
    vm->ready_count = 0;
    vm->ready_capacity = 0;
    vm->timer_queue = nullptr;
    vm->timer_count = 0;
    vm->timer_capacity = 0;
    vm->userdata_types = nullptr;
    vm->userdata_type_count = 0;
    vm->userdata_type_capacity = 0;
    vm->refs = nullptr;
    vm->ref_capacity = 0;
    vm->allow_io = true;
    vm->allow_os_env = true;
    vm->allow_require_fs = true;
    vm->readonly_builtins = false;
    vm->enforce_path_jail = false;
    vm->on_print = nullptr;
    vm->on_require = nullptr;
    vm->host_userdata = nullptr;
    vm->max_instructions = 0;
    vm->instruction_count = 0;
    vm->timeout_seconds = 0.0;
    vm->exec_deadline = 0.0;
    atomic_init(&vm->interrupt_requested, false);
    vm->max_string_length = 0;
    vm->max_table_entries = 0;
    vm->max_call_depth = JUST_FRAMES_MAX;
    vm->max_tasks = 0;
    vm->max_wait_seconds = 0.0;

    just_vm_register_builtins(vm);

    vm->heap.on_gc = vm_gc_callback;
    vm->heap.gc_userdata = vm;
    vm->heap.gc_suppress_depth--;
}

void just_vm_free(JustVM* vm) {
    free(vm->ready_queue);
    vm->ready_queue = nullptr;
    vm->ready_count = 0;
    vm->ready_capacity = 0;

    free(vm->timer_queue);
    vm->timer_queue = nullptr;
    vm->timer_count = 0;
    vm->timer_capacity = 0;

    free(vm->userdata_types);
    vm->userdata_types = nullptr;
    vm->userdata_type_count = 0;
    vm->userdata_type_capacity = 0;

    free(vm->refs);
    vm->refs = nullptr;
    vm->ref_capacity = 0;

    just_heap_free(&vm->heap);
    vm->main_thread = nullptr;
    vm->current_thread = nullptr;
    vm->builtins = nullptr;
    vm->module_env = nullptr;
    vm->module_exports = nullptr;
    vm->modules = nullptr;
    vm->loading_sentinel = nullptr;
    vm->project_root = nullptr;
    vm->pairs_mt = nullptr;
    vm->ipairs_mt = nullptr;
    vm->enum_mt = nullptr;
    vm->string_mt = nullptr;
    vm->number_mt = nullptr;
    vm->cli_args = nullptr;
    vm->coro_wrap_mt = nullptr;
    vm->gc_key_str = nullptr;
    vm->mode_key_str = nullptr;
    vm->temp_root_count = 0;
    vm->pcall_depth = 0;
    vm->yield_requested = false;
    vm->fatal_error = JUST_INTERPRET_OK;
    vm->error_value = JUST_NIL();
}


JustInterpretResult just_vm_execute_function(
    JustVM* vm,
    JustObjFunction* script_fn,
    const char* module_dir,
    JustValue* out_result
) {
    just_vm_reset_exec_budget(vm);
    vm->heap.gc_suppress_depth++;
    JustObjClosure* script_closure = just_closure_new(&vm->heap, script_fn);
    script_closure->module_env = vm->module_env;
    script_closure->module_exports = vm->module_exports;
    script_closure->module_dir = module_dir != nullptr
        ? just_string_from_cstr(&vm->heap, module_dir)
        : vm->project_root;
    vm->current_thread = vm->main_thread;
    vm->main_thread->status = JUST_THREAD_RUNNING;
    vm->main_thread->stack_top = vm->main_thread->stack;
    vm->main_thread->frame_count = 0;
    vm->main_thread->open_upvalues = nullptr;
    vm->temp_root_count = 0;
    vm->yield_requested = false;

    just_vm_push(vm, JUST_OBJ(script_closure));
    bool ok = just_vm_call_closure(vm, script_closure, 0, 1);
    vm->heap.gc_suppress_depth--;
    if (!ok) {
        return vm->fatal_error != JUST_INTERPRET_OK ? vm->fatal_error : JUST_INTERPRET_RUNTIME_ERROR;
    }

    JustInterpretResult res = just_vm_run_until(vm, 0, out_result);
    if (res == JUST_INTERPRET_OK && (vm->ready_count > 0 || vm->timer_count > 0)) {
        just_vm_run_scheduler(vm);
        if (vm->fatal_error != JUST_INTERPRET_OK) {
            return vm->fatal_error;
        }
    }
    return res;
}

JustInterpretResult just_vm_interpret(
    JustVM* vm,
    const char* source,
    JustValue* out_result
) {
    vm->error_message[0] = '\0';

    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(source, &arena, &program);
    if (parse_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", parse_res.error_message);
        just_arena_free(&arena);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    JustObjFunction* script_fn = nullptr;
    JustCompileResult comp_res = just_compile_program(&vm->heap, &program, &script_fn);
    just_arena_free(&arena);

    if (comp_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", comp_res.error_message);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    return just_vm_execute_function(vm, script_fn, nullptr, out_result);
}

bool just_vm_run_module_source(
    JustVM* vm,
    const char* source,
    const char* source_name,
    const char* module_dir,
    JustValue* out_export
) {
    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(source, &arena, &program);
    if (parse_res.had_error) {
        just_vm_runtime_error(vm, "%s", parse_res.error_message);
        just_arena_free(&arena);
        return false;
    }

    JustObjFunction* mod_fn = nullptr;
    JustCompileResult comp_res = just_compile_program_named(&vm->heap, &program, source_name, &mod_fn);
    just_arena_free(&arena);

    if (comp_res.had_error) {
        just_vm_runtime_error(vm, "%s", comp_res.error_message);
        return false;
    }

    vm->heap.gc_suppress_depth++;
    JustObjTable* mod_env = just_table_new(&vm->heap);
    JustObjTable* mod_exports = just_table_new(&vm->heap);
    JustObjString* mod_dir_str = just_string_from_cstr(&vm->heap, module_dir != nullptr ? module_dir : ".");
    JustObjClosure* mod_closure = just_closure_new(&vm->heap, mod_fn);
    mod_closure->module_env = mod_env;
    mod_closure->module_exports = mod_exports;
    mod_closure->module_dir = mod_dir_str;
    just_vm_gc_push_root(vm, JUST_OBJ(mod_exports));
    vm->heap.gc_suppress_depth--;

    JustValue explicit_ret = JUST_NIL();
    bool ok = just_vm_call_sync(vm, JUST_OBJ(mod_closure), 0, nullptr, &explicit_ret);
    just_vm_gc_pop_roots(vm, 1);
    if (!ok) {
        return false;
    }

    // Explicit top-level `return value` overrides auto-exports (Lua style),
    // otherwise return the collected `public` exports table.
    *out_export = !JUST_IS_NIL(explicit_ret) ? explicit_ret : JUST_OBJ(mod_exports);
    return true;
}

JustInterpretResult just_vm_interpret_file(
    JustVM* vm,
    const char* file_path,
    JustValue* out_result
) {
    FILE* f = fopen(file_path, "rb");
    if (f == nullptr) {
        snprintf(vm->error_message, sizeof(vm->error_message), "Cannot open file '%s'.", file_path);
        return JUST_INTERPRET_RUNTIME_ERROR;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < 0) {
        fclose(f);
        snprintf(vm->error_message, sizeof(vm->error_message), "Failed to read file '%s'.", file_path);
        return JUST_INTERPRET_RUNTIME_ERROR;
    }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (buf == nullptr) {
        fclose(f);
        return JUST_INTERPRET_RUNTIME_ERROR;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    buf[n] = '\0';
    fclose(f);

    // Derive file directory for relative require() from this entry file.
    const char* slash = strrchr(file_path, '/');
    char dir_buf[512];
    if (slash == nullptr) {
        snprintf(dir_buf, sizeof(dir_buf), ".");
    } else {
        size_t dlen = (size_t)(slash - file_path);
        if (dlen == 0) {
            snprintf(dir_buf, sizeof(dir_buf), "/");
        } else {
            if (dlen >= sizeof(dir_buf)) dlen = sizeof(dir_buf) - 1;
            memcpy(dir_buf, file_path, dlen);
            dir_buf[dlen] = '\0';
        }
    }

    vm->error_message[0] = '\0';
    JustArena arena;
    just_arena_init(&arena, 4096);

    JustProgram program = {0};
    JustParseResult parse_res = just_parse(buf, &arena, &program);
    if (parse_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", parse_res.error_message);
        just_arena_free(&arena);
        free(buf);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    JustObjFunction* script_fn = nullptr;
    JustCompileResult comp_res = just_compile_program_named(&vm->heap, &program, file_path, &script_fn);
    just_arena_free(&arena);
    free(buf);

    if (comp_res.had_error) {
        snprintf(vm->error_message, sizeof(vm->error_message), "%s", comp_res.error_message);
        return JUST_INTERPRET_COMPILE_ERROR;
    }

    vm->heap.gc_suppress_depth++;
    JustObjClosure* script_closure = just_closure_new(&vm->heap, script_fn);
    script_closure->module_env = vm->module_env;
    script_closure->module_exports = vm->module_exports;
    script_closure->module_dir = just_string_from_cstr(&vm->heap, dir_buf);
    vm->current_thread = vm->main_thread;
    vm->main_thread->status = JUST_THREAD_RUNNING;
    vm->main_thread->stack_top = vm->main_thread->stack;
    vm->main_thread->frame_count = 0;
    vm->main_thread->open_upvalues = nullptr;
    vm->temp_root_count = 0;
    vm->yield_requested = false;

    just_vm_push(vm, JUST_OBJ(script_closure));
    bool ok = just_vm_call_closure(vm, script_closure, 0, 1);
    vm->heap.gc_suppress_depth--;
    if (!ok) {
        return JUST_INTERPRET_RUNTIME_ERROR;
    }

    JustInterpretResult res = just_vm_run_until(vm, 0, out_result);
    if (res == JUST_INTERPRET_OK && (vm->ready_count > 0 || vm->timer_count > 0)) {
        just_vm_run_scheduler(vm);
    }
    return res;
}

