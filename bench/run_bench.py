#!/usr/bin/env python3
import os
import shutil
import statistics
import subprocess
import sys
import time

BENCHMARKS = [
    ("01_fib",           "Recursive fib(32)"),
    ("02_sum_loop",      "Numeric for loop (5M)"),
    ("03_table_ops",     "Table insert+lookup (100k)"),
    ("04_metatable_vec", "Metatable __add + :dot (200k)"),
    ("05_closures",      "Closures + upvalues (200k)"),
    ("06_coroutines",    "Coroutine yield/resume (200k)"),
]

RUNS = 3

def find_luau():
    for candidate in ["/tmp/luau-bin/luau", shutil.which("luau")]:
        if candidate and os.path.isfile(candidate) and os.access(candidate, os.X_OK):
            return candidate
    return None

def run_once(cmd):
    t0 = time.perf_counter()
    p = subprocess.run(cmd, capture_output=True, text=True)
    dt_ms = (time.perf_counter() - t0) * 1000.0
    if p.returncode != 0:
        raise RuntimeError(f"Command failed ({cmd}): {p.stderr.strip()}")
    return dt_ms, p.stdout.strip()

def bench_runtime(cmd):
    # Warmup
    _, out = run_once(cmd)
    times = []
    for _ in range(RUNS):
        dt, out2 = run_once(cmd)
        if out2 != out:
            raise RuntimeError(f"Non-deterministic output: {out!r} vs {out2!r}")
        times.append(dt)
    return statistics.median(times), out

def norm_num(s):
    try:
        return f"{float(s):.6g}"
    except ValueError:
        return s

def main():
    just_bin = "./build/just"
    lua51_bin = shutil.which("lua5.1")
    luau_bin = find_luau()

    if not os.path.isfile(just_bin):
        print("Error: ./build/just not found. Run `make release` first.", file=sys.stderr)
        sys.exit(1)

    runtimes = [("JustScript", just_bin, ".jus")]
    if lua51_bin:
        runtimes.append(("Lua 5.1.5", lua51_bin, ".lua"))
    if luau_bin:
        runtimes.append(("Luau (VM)", luau_bin, ".lua"))
        runtimes.append(("Luau (--codegen)", luau_bin, ".lua"))

    print(f"Benchmarking (median of {RUNS} runs after 1 warmup):")
    header = f"{'Benchmark':<30} | {'JustScript':>11} | {'Lua 5.1.5':>11} | {'Luau VM':>11} | {'Luau JIT':>11} | {'vs Lua5.1':>10} | {'vs Luau':>10}"
    print("-" * len(header))
    print(header)
    print("-" * len(header))

    for key, label in BENCHMARKS:
        results = {}
        outputs = {}
        for name, exe, ext in runtimes:
            script = os.path.join("bench", key + ext)
            if name == "Luau (--codegen)":
                cmd = [exe, "--codegen", script]
            else:
                cmd = [exe, script]
            ms, out = bench_runtime(cmd)
            results[name] = ms
            outputs[name] = out

        # Verify all runtimes produced the exact same mathematical result!
        expected = norm_num(outputs["JustScript"])
        for name, out in outputs.items():
            if norm_num(out) != expected:
                print(f"[MISMATCH] {key}: JustScript={outputs['JustScript']} vs {name}={out}", file=sys.stderr)
                sys.exit(1)

        js_ms = results["JustScript"]
        l51_ms = results.get("Lua 5.1.5")
        luau_ms = results.get("Luau (VM)")
        jit_ms = results.get("Luau (--codegen)")

        s_js = f"{js_ms:8.2f} ms"
        s_51 = f"{l51_ms:8.2f} ms" if l51_ms is not None else "        n/a"
        s_lu = f"{luau_ms:8.2f} ms" if luau_ms is not None else "        n/a"
        s_jt = f"{jit_ms:8.2f} ms" if jit_ms is not None else "        n/a"
        r_51 = f"{js_ms / l51_ms:8.2f}x" if l51_ms else "       n/a"
        r_lu = f"{js_ms / luau_ms:8.2f}x" if luau_ms else "       n/a"
        print(f"{label:<30} | {s_js:>11} | {s_51:>11} | {s_lu:>11} | {s_jt:>11} | {r_51:>10} | {r_lu:>10}")

    print("-" * len(header))
    print("Ratio = JustScript_ms / Other_ms (1.0x = equal, <1.0x = JustScript faster, >1.0x = slower).")

if __name__ == "__main__":
    main()
