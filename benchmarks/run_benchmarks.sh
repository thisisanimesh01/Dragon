#!/usr/bin/env bash
set -euo pipefail

DRAGON_BIN="${1:-./build/dragon}"
ITERATIONS="${2:-5}"
OUT_JSON="${3:-benchmarks/results.json}"
OUT_TXT="${4:-benchmarks/results_comparison.txt}"

python3 - "$DRAGON_BIN" "$ITERATIONS" "$OUT_JSON" "$OUT_TXT" << 'EOF'
import json
import platform
import shutil
import statistics
import subprocess
import sys
import time

dragon_bin = sys.argv[1]
iterations = int(sys.argv[2])
out_json = sys.argv[3]
out_txt = sys.argv[4]

workloads = [
    ("startup_hello", ["examples/hello.drn"]),
    ("loop_arithmetic_50k", ["benchmarks/loop_arithmetic.drn"]),
    ("fib_recursive_22", ["benchmarks/fib_recursive.drn"]),
    ("list_ops_5k", ["benchmarks/list_ops.drn"]),
    ("prime_sieve_1500", ["benchmarks/prime_sieve.drn"]),
]

def measure(cmd):
    # Warm-up
    subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
    timings = []
    for _ in range(iterations):
        t0 = time.perf_counter()
        subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
        t1 = time.perf_counter()
        timings.append((t1 - t0) * 1000.0)
    return {
        "median_ms": round(statistics.median(timings), 2),
        "min_ms": round(min(timings), 2),
        "max_ms": round(max(timings), 2),
        "stdev_ms": round(statistics.stdev(timings), 2) if len(timings) > 1 else 0.0,
    }

results = {
    "binary": dragon_bin,
    "platform": platform.platform(),
    "machine": platform.machine(),
    "iterations": iterations,
    "workloads": {},
}

lines = [
    f"Dragon Engine Comparison Benchmarks (Iterations: {iterations}, Warm-up: 1)",
    f"Platform: {platform.platform()} ({platform.machine()})",
    "",
    f"{'Workload':<22} {'Tree (ms)':>11} {'VM (ms)':>11} {'Speedup':>9}",
    "-" * 57,
]

for name, args in workloads:
    tree_res = measure([dragon_bin, "--engine=tree"] + args)
    vm_res = measure([dragon_bin, "--engine=vm"] + args)
    speedup = tree_res["median_ms"] / vm_res["median_ms"] if vm_res["median_ms"] > 0 else 0.0
    results["workloads"][name] = {"tree": tree_res, "vm": vm_res, "vm_speedup": round(speedup, 2)}
    lines.append(f"{name:<22} {tree_res['median_ms']:11.2f} {vm_res['median_ms']:11.2f} {speedup:8.2f}x")

if shutil.which("python3"):
    py_fib = measure(["python3", "-c", "def fib(n):\n return n if n<=1 else fib(n-1)+fib(n-2)\nprint(fib(22))"])
    py_loop = measure(["python3", "-c", "acc=0\nfor i in range(50000): acc+=(i*3-1)%97\nprint(acc)"])
    results["python3_reference"] = {"fib_recursive_22": py_fib, "loop_arithmetic_50k": py_loop}
    lines.append("")
    lines.append(f"Python3 reference: fib_recursive_22={py_fib['median_ms']:.2f} ms, loop_arithmetic_50k={py_loop['median_ms']:.2f} ms")

report = "\n".join(lines) + "\n"
print(report, end="")
with open(out_txt, "w") as f:
    f.write(report)
with open(out_json, "w") as f:
    json.dump(results, f, indent=2)
EOF
