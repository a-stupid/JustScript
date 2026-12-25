#include "stdlib_internal.h"

#include <math.h>

static const double JUST_PI = 3.14159265358979323846;
static const double JUST_E  = 2.71828182845904523536;

static uint64_t rotl64(uint64_t x, int k) {
    return (x << k) | (x >> (64 - k));
}

static uint64_t xoshiro256ss_next(uint64_t s[4]) {
    uint64_t result = rotl64(s[1] * 5ULL, 7) * 9ULL;
    uint64_t t = s[1] << 17;
    s[2] ^= s[0];
    s[3] ^= s[1];
    s[1] ^= s[2];
    s[0] ^= s[3];
    s[2] ^= t;
    s[3] = rotl64(s[3], 45);
    return result;
}

static uint64_t splitmix64(uint64_t* x) {
    uint64_t z = (*x += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

#define DEFINE_UNARY_MATH(fn_name, c_fn, label)                                 \
    static int fn_name(JustVM* vm, int argc, JustValue* argv) {                 \
        if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {                             \
            just_vm_runtime_error(vm, "math." label " expects a number.");      \
            return -1;                                                          \
        }                                                                       \
        just_vm_push(vm, JUST_NUMBER(c_fn(JUST_AS_NUMBER(argv[0]))));           \
        return 1;                                                               \
    }

DEFINE_UNARY_MATH(math_sqrt,  sqrt,  "sqrt")
DEFINE_UNARY_MATH(math_abs,   fabs,  "abs")
DEFINE_UNARY_MATH(math_floor, floor, "floor")
DEFINE_UNARY_MATH(math_ceil,  ceil,  "ceil")
DEFINE_UNARY_MATH(math_round, round, "round")
DEFINE_UNARY_MATH(math_sin,   sin,   "sin")
DEFINE_UNARY_MATH(math_cos,   cos,   "cos")
DEFINE_UNARY_MATH(math_tan,   tan,   "tan")
DEFINE_UNARY_MATH(math_asin,  asin,  "asin")
DEFINE_UNARY_MATH(math_acos,  acos,  "acos")
DEFINE_UNARY_MATH(math_atan,  atan,  "atan")
DEFINE_UNARY_MATH(math_log10, log10, "log10")
DEFINE_UNARY_MATH(math_exp,   exp,   "exp")

static int math_log(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.log expects (number [, base]).");
        return -1;
    }
    double x = JUST_AS_NUMBER(argv[0]);
    if (argc >= 2 && !JUST_IS_NIL(argv[1])) {
        if (!JUST_IS_NUMBER(argv[1])) {
            just_vm_runtime_error(vm, "math.log: base must be a number.");
            return -1;
        }
        just_vm_push(vm, JUST_NUMBER(log(x) / log(JUST_AS_NUMBER(argv[1]))));
        return 1;
    }
    just_vm_push(vm, JUST_NUMBER(log(x)));
    return 1;
}

static int math_atan2(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_NUMBER(argv[0]) || !JUST_IS_NUMBER(argv[1])) {
        just_vm_runtime_error(vm, "math.atan2 expects (y, x).");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(atan2(JUST_AS_NUMBER(argv[0]), JUST_AS_NUMBER(argv[1]))));
    return 1;
}

static int math_pow(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_NUMBER(argv[0]) || !JUST_IS_NUMBER(argv[1])) {
        just_vm_runtime_error(vm, "math.pow expects (number, number).");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(pow(JUST_AS_NUMBER(argv[0]), JUST_AS_NUMBER(argv[1]))));
    return 1;
}

static int math_deg(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.deg expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(JUST_AS_NUMBER(argv[0]) * (180.0 / JUST_PI)));
    return 1;
}

static int math_rad(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.rad expects a number.");
        return -1;
    }
    just_vm_push(vm, JUST_NUMBER(JUST_AS_NUMBER(argv[0]) * (JUST_PI / 180.0)));
    return 1;
}

static int math_sign(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.sign expects a number.");
        return -1;
    }
    double v = JUST_AS_NUMBER(argv[0]);
    double s = v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0);
    just_vm_push(vm, JUST_NUMBER(s));
    return 1;
}

static int math_lerp(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 3 || !JUST_IS_NUMBER(argv[0]) || !JUST_IS_NUMBER(argv[1]) || !JUST_IS_NUMBER(argv[2])) {
        just_vm_runtime_error(vm, "math.lerp expects (a, b, t).");
        return -1;
    }
    double a = JUST_AS_NUMBER(argv[0]);
    double b = JUST_AS_NUMBER(argv[1]);
    double t = JUST_AS_NUMBER(argv[2]);
    just_vm_push(vm, JUST_NUMBER(a + (b - a) * t));
    return 1;
}

static int math_isnan(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_push(vm, JUST_BOOL(false));
        return 1;
    }
    just_vm_push(vm, JUST_BOOL(isnan(JUST_AS_NUMBER(argv[0])) != 0));
    return 1;
}

static int math_isinf(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_push(vm, JUST_BOOL(false));
        return 1;
    }
    just_vm_push(vm, JUST_BOOL(isinf(JUST_AS_NUMBER(argv[0])) != 0));
    return 1;
}

static int math_min(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.min expects at least one number.");
        return -1;
    }
    double m = JUST_AS_NUMBER(argv[0]);
    for (int i = 1; i < argc; i++) {
        if (!JUST_IS_NUMBER(argv[i])) {
            just_vm_runtime_error(vm, "math.min expects numbers.");
            return -1;
        }
        double v = JUST_AS_NUMBER(argv[i]);
        if (v < m) m = v;
    }
    just_vm_push(vm, JUST_NUMBER(m));
    return 1;
}

static int math_max(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.max expects at least one number.");
        return -1;
    }
    double m = JUST_AS_NUMBER(argv[0]);
    for (int i = 1; i < argc; i++) {
        if (!JUST_IS_NUMBER(argv[i])) {
            just_vm_runtime_error(vm, "math.max expects numbers.");
            return -1;
        }
        double v = JUST_AS_NUMBER(argv[i]);
        if (v > m) m = v;
    }
    just_vm_push(vm, JUST_NUMBER(m));
    return 1;
}

static int math_clamp(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 3 || !JUST_IS_NUMBER(argv[0]) || !JUST_IS_NUMBER(argv[1]) || !JUST_IS_NUMBER(argv[2])) {
        just_vm_runtime_error(vm, "math.clamp expects (val, lo, hi).");
        return -1;
    }
    double v = JUST_AS_NUMBER(argv[0]);
    double lo = JUST_AS_NUMBER(argv[1]);
    double hi = JUST_AS_NUMBER(argv[2]);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    just_vm_push(vm, JUST_NUMBER(v));
    return 1;
}

static int math_randomseed(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.randomseed expects a number.");
        return -1;
    }
    uint64_t seed = (uint64_t)(int64_t)JUST_AS_NUMBER(argv[0]);
    for (int i = 0; i < 4; i++) {
        vm->rng_state[i] = splitmix64(&seed);
    }
    return 0;
}

static int math_random(JustVM* vm, int argc, JustValue* argv) {
    uint64_t r = xoshiro256ss_next(vm->rng_state);
    if (argc == 0) {
        // Uniform double in [0, 1) using top 53 bits.
        double u = (double)(r >> 11) * (1.0 / 9007199254740992.0);
        just_vm_push(vm, JUST_NUMBER(u));
        return 1;
    }
    if (!JUST_IS_NUMBER(argv[0])) {
        just_vm_runtime_error(vm, "math.random expects numbers.");
        return -1;
    }
    int64_t lo = 1;
    int64_t hi = (int64_t)JUST_AS_NUMBER(argv[0]);
    if (argc >= 2 && !JUST_IS_NIL(argv[1])) {
        if (!JUST_IS_NUMBER(argv[1])) {
            just_vm_runtime_error(vm, "math.random expects numbers.");
            return -1;
        }
        lo = hi;
        hi = (int64_t)JUST_AS_NUMBER(argv[1]);
    }
    if (lo > hi) {
        just_vm_runtime_error(vm, "math.random: interval is empty.");
        return -1;
    }
    uint64_t span = (uint64_t)(hi - lo) + 1ULL;
    int64_t out = lo + (int64_t)(r % span);
    just_vm_push(vm, JUST_NUMBER((double)out));
    return 1;
}

static void register_number_ops(JustVM* vm, JustObjTable* t) {
    just_stdlib_set_fn(vm, t, "sqrt", math_sqrt);
    just_stdlib_set_fn(vm, t, "abs", math_abs);
    just_stdlib_set_fn(vm, t, "floor", math_floor);
    just_stdlib_set_fn(vm, t, "ceil", math_ceil);
    just_stdlib_set_fn(vm, t, "round", math_round);
    just_stdlib_set_fn(vm, t, "sin", math_sin);
    just_stdlib_set_fn(vm, t, "cos", math_cos);
    just_stdlib_set_fn(vm, t, "tan", math_tan);
    just_stdlib_set_fn(vm, t, "asin", math_asin);
    just_stdlib_set_fn(vm, t, "acos", math_acos);
    just_stdlib_set_fn(vm, t, "atan", math_atan);
    just_stdlib_set_fn(vm, t, "atan2", math_atan2);
    just_stdlib_set_fn(vm, t, "log", math_log);
    just_stdlib_set_fn(vm, t, "log10", math_log10);
    just_stdlib_set_fn(vm, t, "exp", math_exp);
    just_stdlib_set_fn(vm, t, "pow", math_pow);
    just_stdlib_set_fn(vm, t, "deg", math_deg);
    just_stdlib_set_fn(vm, t, "rad", math_rad);
    just_stdlib_set_fn(vm, t, "sign", math_sign);
    just_stdlib_set_fn(vm, t, "lerp", math_lerp);
    just_stdlib_set_fn(vm, t, "isnan", math_isnan);
    just_stdlib_set_fn(vm, t, "isinf", math_isinf);
    just_stdlib_set_fn(vm, t, "min", math_min);
    just_stdlib_set_fn(vm, t, "max", math_max);
    just_stdlib_set_fn(vm, t, "clamp", math_clamp);
}

JustObjTable* just_build_number_methods(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    register_number_ops(vm, t);
    just_table_make_readonly(t);
    return t;
}

JustObjTable* just_build_std_math(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_num(vm, t, "PI", JUST_PI);
    just_stdlib_set_num(vm, t, "E", JUST_E);
    just_stdlib_set_num(vm, t, "HUGE", (double)INFINITY);
    register_number_ops(vm, t);
    just_stdlib_set_fn(vm, t, "random", math_random);
    just_stdlib_set_fn(vm, t, "randomseed", math_randomseed);
    just_table_make_readonly(t);
    return t;
}
