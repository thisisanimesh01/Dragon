#!/usr/bin/env bash
set -euo pipefail

DRAGON_BIN="${1:-./build/dragon}"
ITERATIONS="${2:-10}"
OUT_JSON="${3:-benchmarks/data_results.json}"
OUT_TXT="${4:-benchmarks/data_results.txt}"

python3 - "$DRAGON_BIN" "$ITERATIONS" "$OUT_JSON" "$OUT_TXT" << 'EOF'
import json
import os
import platform
import re
import statistics
import subprocess
import sys
import time

dragon_bin = sys.argv[1]
iterations = int(sys.argv[2])
out_json = sys.argv[3]
out_txt = sys.argv[4]

workloads = [
    ("base64_roundtrip", "benchmarks/data/base64_roundtrip.drn", "4096 B x 5 encode/decode"),
    ("hex_roundtrip", "benchmarks/data/hex_roundtrip.drn", "4096 B x 5 encode/decode"),
    ("bytes_conversions", "benchmarks/data/bytes_conversions.drn", "1000 int<->bytes + slice/concat"),
    ("csv_roundtrip", "benchmarks/data/csv_roundtrip.drn", "401 rows quoted CSV parse+stringify"),
    ("regex_match_replace", "benchmarks/data/regex_match_replace.drn", "3800 B find_all + replace"),
    ("statistics_summary", "benchmarks/data/statistics_summary.drn", "2000 floats mean/median/stddev/p95"),
    ("collections_pipeline", "benchmarks/data/collections_pipeline.drn", "500 items filter/map/reduce/unique/freq/sort_by"),
    ("csv_to_json", "benchmarks/data/csv_to_json.drn", "450-row CSV->headers->stats->JSON"),
]

def get_git_sha():
    try:
        return subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
    except Exception:
        return "unknown"

def measure_rss_kb(cmd):
    if platform.system() == "Darwin":
        p = subprocess.run(["/usr/bin/time", "-l"] + cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=True)
        m = re.search(r"(\d+)\s+maximum resident set size", p.stderr)
        if m:
            return round(int(m.group(1)) / 1024.0, 1)
    elif os.path.exists("/usr/bin/time"):
        p = subprocess.run(["/usr/bin/time", "-v"] + cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=True)
        m = re.search(r"Maximum resident set size \(kbytes\):\s+(\d+)", p.stderr)
        if m:
            return round(float(m.group(1)), 1)
    return None

def run_capture(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=True)
    return p.stdout

def measure(cmd):
    for _ in range(2):
        subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
    timings = []
    for _ in range(iterations):
        t0 = time.perf_counter()
        subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
        t1 = time.perf_counter()
        timings.append((t1 - t0) * 1000.0)
    rss_kb = measure_rss_kb(cmd)
    return {
        "median_ms": round(statistics.median(timings), 2),
        "min_ms": round(min(timings), 2),
        "max_ms": round(max(timings), 2),
        "stdev_ms": round(statistics.stdev(timings), 2) if len(timings) > 1 else 0.0,
        "peak_rss_kb": rss_kb,
    }

git_sha = get_git_sha()
results = {
    "binary": dragon_bin,
    "git_sha": git_sha,
    "platform": platform.platform(),
    "machine": platform.machine(),
    "build_flags": "Release (-O3 -DNDEBUG)",
    "iterations": iterations,
    "warmup_runs": 2,
    "workloads": {},
}

lines = [
    f"Dragon Phase 5 M1 Data-Processing Benchmarks (Iterations: {iterations}, Warm-up: 2)",
    f"Platform: {platform.platform()} ({platform.machine()}) | Build: Release (-O3 -DNDEBUG) | Git SHA: {git_sha[:12]}",
    "",
    f"{'Workload':<22} {'Tree (ms)':>10} {'VM-O0 (ms)':>11} {'VM-O1 (ms)':>11} {'RSS (KB)':>10} {'Params'}",
    "-" * 96,
]

for name, path, params in workloads:
    c_tree = [dragon_bin, "--engine=tree", path]
    c_o0 = [dragon_bin, "--engine=vm", "-O0", path]
    c_o1 = [dragon_bin, "--engine=vm", "-O1", path]
    out_tree = run_capture(c_tree)
    out_o0 = run_capture(c_o0)
    out_o1 = run_capture(c_o1)
    if not (out_tree == out_o0 == out_o1):
        raise RuntimeError(f"Output parity mismatch on {name}:\ntree={out_tree!r}\no0={out_o0!r}\no1={out_o1!r}")
    r_tree = measure(c_tree)
    r_o0 = measure(c_o0)
    r_o1 = measure(c_o1)
    results["workloads"][name] = {
        "parameters": params,
        "tree": r_tree,
        "vm_o0": r_o0,
        "vm_o1": r_o1,
    }
    rss_str = f"{r_o1['peak_rss_kb']:.0f}" if r_o1["peak_rss_kb"] is not None else "n/a"
    lines.append(f"{name:<22} {r_tree['median_ms']:10.2f} {r_o0['median_ms']:11.2f} {r_o1['median_ms']:11.2f} {rss_str:>10} {params}")

report = "\n".join(lines) + "\n"
print(report, end="")
with open(out_txt, "w") as f:
    f.write(report)
with open(out_json, "w") as f:
    json.dump(results, f, indent=2)
EOF