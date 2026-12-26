#define _POSIX_C_SOURCE 200809L

#include "stdlib_internal.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static int os_clock(JustVM* vm, [[maybe_unused]] int argc, [[maybe_unused]] JustValue* argv) {
    just_vm_push(vm, JUST_NUMBER(just_vm_monotonic_seconds()));
    return 1;
}

static int os_getenv(JustVM* vm, int argc, JustValue* argv) {
    if (!vm->allow_os_env) {
        just_vm_runtime_error(vm, "os.getenv is disabled in sandbox mode.");
        return -1;
    }
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "os.getenv expects a string.");
        return -1;
    }
    const char* val = getenv(JUST_AS_CSTRING(argv[0]));
    if (val == nullptr) {
        just_vm_push(vm, JUST_NIL());
    } else {
        just_vm_push(vm, JUST_OBJ(just_string_from_cstr(&vm->heap, val)));
    }
    return 1;
}

static int os_time(JustVM* vm, [[maybe_unused]] int argc, [[maybe_unused]] JustValue* argv) {
    just_vm_push(vm, JUST_NUMBER((double)time(nullptr)));
    return 1;
}

static int os_date(JustVM* vm, int argc, JustValue* argv) {
    const char* fmt = "%Y-%m-%d %H:%M:%S";
    if (argc >= 1 && !JUST_IS_NIL(argv[0])) {
        if (!JUST_IS_STRING(argv[0])) {
            just_vm_runtime_error(vm, "os.date: format must be a string.");
            return -1;
        }
        fmt = JUST_AS_CSTRING(argv[0]);
    }
    time_t ts = time(nullptr);
    if (argc >= 2 && !JUST_IS_NIL(argv[1])) {
        if (!JUST_IS_NUMBER(argv[1])) {
            just_vm_runtime_error(vm, "os.date: timestamp must be a number.");
            return -1;
        }
        ts = (time_t)JUST_AS_NUMBER(argv[1]);
    }

    bool use_utc = false;
    if (fmt[0] == '!') {
        use_utc = true;
        fmt++;
    }

    struct tm tm_val;
#ifdef _WIN32
    errno_t tm_err = use_utc ? gmtime_s(&tm_val, &ts) : localtime_s(&tm_val, &ts);
    struct tm* res_tm = (tm_err == 0) ? &tm_val : nullptr;
#else
    struct tm* res_tm = use_utc ? gmtime_r(&ts, &tm_val) : localtime_r(&ts, &tm_val);
#endif
    if (res_tm == nullptr) {
        just_vm_runtime_error(vm, "os.date: invalid timestamp.");
        return -1;
    }

    char buf[256];
    size_t n = strftime(buf, sizeof(buf), fmt, res_tm);
    just_vm_push(vm, JUST_OBJ(just_string_copy(&vm->heap, buf, n)));
    return 1;
}

static int os_exit(JustVM* vm, int argc, JustValue* argv) {
    if (!vm->allow_os_env) {
        just_vm_runtime_error(vm, "os.exit is disabled in sandbox mode.");
        return -1;
    }
    int code = 0;
    if (argc >= 1 && !JUST_IS_NIL(argv[0])) {
        if (!JUST_IS_NUMBER(argv[0])) {
            just_vm_runtime_error(vm, "os.exit: exit code must be a number.");
            return -1;
        }
        code = (int)JUST_AS_NUMBER(argv[0]);
    }
    exit(code);
}

static int os_platform(JustVM* vm, [[maybe_unused]] int argc, [[maybe_unused]] JustValue* argv) {
#if defined(_WIN32) || defined(_WIN64)
    const char* plat = "windows";
#elif defined(__APPLE__)
    const char* plat = "macos";
#elif defined(__linux__)
    const char* plat = "linux";
#else
    const char* plat = "unknown";
#endif
    just_vm_push(vm, JUST_OBJ(just_string_from_cstr(&vm->heap, plat)));
    return 1;
}

JustObjTable* just_build_std_os(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, t, "clock", os_clock);
    just_stdlib_set_fn(vm, t, "getenv", os_getenv);
    just_stdlib_set_fn(vm, t, "time", os_time);
    just_stdlib_set_fn(vm, t, "date", os_date);
    just_stdlib_set_fn(vm, t, "exit", os_exit);
    just_stdlib_set_fn(vm, t, "platform", os_platform);
    JustObjString* k_args = just_string_from_cstr(&vm->heap, "args");
    (void)just_table_rawset(&vm->heap, t, JUST_OBJ(k_args),
                            vm->cli_args != nullptr ? JUST_OBJ(vm->cli_args) : JUST_NIL());
    just_table_make_readonly(t);
    return t;
}
