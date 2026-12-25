#!/usr/bin/env bash
set -euo pipefail

DRAGON_BIN="${1:-./build/dragon}"
ITERATIONS="${2:-5}"
OUT_FILE="${3:-benchmarks/results.txt}"

python3 - "$DRAGON_BIN" "$ITERATIONS" "$OUT_FILE" << 'EOF'
import platform
import statistics
import subprocess
import sys
import time

dragon_bin = sys.argv[1]
iterations = int(sys.argv[2])
out_file = sys.argv[3]

workloads = [
    ("startup_hello", ["examples/hello.drn"]),
    ("loop_arithmetic_50k", ["benchmarks/loop_arithmetic.drn"]),
    ("fib_recursive_22", ["benchmarks/fib_recursive.drn"]),
    ("list_ops_5k", ["benchmarks/list_ops.drn"]),
    ("prime_sieve_1500", ["benchmarks/prime_sieve.drn"]),
]

lines = []
lines.append(f"Dragon Benchmark Results")
lines.append(f"Binary: {dragon_bin}")
lines.append(f"Platform: {platform.platform()}")
lines.append(f"Machine: {platform.machine()}")
lines.append(f"Iterations per workload: {iterations}")
lines.append("")
lines.append(f"{'Workload':<24} {'Median (ms)':>12} {'Min (ms)':>12} {'Max (ms)':>12} {'Stdev (ms)':>12}")
lines.append("-" * 76)

for name, args in workloads:
    timings = []
    for _ in range(iterations):
        t0 = time.perf_counter()
        res = subprocess.run([dragon_bin] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        t1 = time.perf_counter()
        if res.returncode != 0:
            print(f"Benchmark {name} failed: {res.stderr.decode()}", file=sys.stderr)
            sys.exit(1)
        timings.append((t1 - t0) * 1000.0)
    med = statistics.median(timings)
    mn = min(timings)
    mx = max(timings)
    sd = statistics.stdev(timings) if len(timings) > 1 else 0.0
    lines.append(f"{name:<24} {med:12.2f} {mn:12.2f} {mx:12.2f} {sd:12.2f}")

report = "\n".join(lines) + "\n"
print(report, end="")
with open(out_file, "w") as f:
    f.write(report)
EOF
