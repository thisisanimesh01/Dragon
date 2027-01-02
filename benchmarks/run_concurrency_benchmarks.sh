#!/usr/bin/env bash
set -euo pipefail

DRAGON_BIN="${1:-./build/dragon}"
ITERATIONS="${2:-5}"
OUT_JSON="${3:-benchmarks/concurrency_results.json}"
OUT_TXT="${4:-benchmarks/concurrency_results.txt}"

python3 - "$DRAGON_BIN" "$ITERATIONS" "$OUT_JSON" "$OUT_TXT" << 'EOF'
import http.server
import json
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import threading
import time

dragon_bin = sys.argv[1]
iterations = int(sys.argv[2])
out_json = sys.argv[3]
out_txt = sys.argv[4]

class BenchHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"10,20,30,40"
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, fmt, *args):
        pass

srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), BenchHandler)
port = srv.server_address[1]
t = threading.Thread(target=srv.serve_forever, daemon=True)
t.start()

tmp_dir = tempfile.mkdtemp(prefix="dragon_conc_bench_")
try:
    mod_path = os.path.join(tmp_dir, "conc_mod.drn")
    with open(mod_path, "w") as f:
        f.write("""import "std/channel" as ch
import "std/http" as http

export def cpu_work(n) {
    let acc = 0
    for i in range(n) {
        acc = acc + (i * 3 + 1) % 97
    }
    return acc
}

export def chan_prod(c, count) {
    for i in range(count) {
        ch.send(c, i, 5000)
    }
    return count
}

export def http_fetch(url) {
    let r = http.get(url, {"timeout_ms": 5000})
    return r["status"]
}
""")

    scripts = {}
    scripts["seq_compute_4x"] = (
        os.path.join(tmp_dir, "seq.drn"),
        ["--sandbox-root", tmp_dir],
        f"""import "{mod_path}" as w
let s = w.cpu_work(8000) + w.cpu_work(8000) + w.cpu_work(8000) + w.cpu_work(8000)
say s
""",
        "4 x 8000-iter compute sequentially",
    )
    scripts["conc_compute_4x"] = (
        os.path.join(tmp_dir, "conc.drn"),
        ["--sandbox-root", tmp_dir],
        f"""import "std/task" as task
let ids = [
    task.spawn("{mod_path}::cpu_work", [8000]),
    task.spawn("{mod_path}::cpu_work", [8000]),
    task.spawn("{mod_path}::cpu_work", [8000]),
    task.spawn("{mod_path}::cpu_work", [8000])
]
let res = task.await_all(ids, 10000)
say res[0] + res[1] + res[2] + res[3]
""",
        "4 x 8000-iter compute across 4 workers",
    )
    scripts["task_spawn_overhead_20"] = (
        os.path.join(tmp_dir, "spawn.drn"),
        ["--sandbox-root", tmp_dir],
        f"""import "std/task" as task
let ids = []
for i in range(20) {{
    push(ids, task.spawn("std/math::gcd", [48, 18]))
}}
let res = task.await_all(ids, 10000)
say len(res)
""",
        "20 task.spawn + await_all (4-worker pool)",
    )
    scripts["channel_throughput_200"] = (
        os.path.join(tmp_dir, "chan.drn"),
        ["--sandbox-root", tmp_dir],
        f"""import "std/task" as task
import "std/channel" as ch
let c = ch.create(32)
let t1 = task.spawn("{mod_path}::chan_prod", [c, 100])
let t2 = task.spawn("{mod_path}::chan_prod", [c, 100])
let total = 0
for i in range(200) {{
    total = total + ch.receive(c, 5000)
}}
task.await_all([t1, t2], 5000)
ch.close(c)
say total
""",
        "200 msgs across 2 producers + 1 consumer (cap 32)",
    )
    scripts["concurrent_local_http_8"] = (
        os.path.join(tmp_dir, "http_conc.drn"),
        ["--sandbox-root", tmp_dir, "--allow-http-host", "127.0.0.1"],
        f"""import "std/task" as task
let url = "http://127.0.0.1:{port}/"
let ids = []
for i in range(8) {{
    push(ids, task.spawn("{mod_path}::http_fetch", [url]))
}}
let res = task.await_all(ids, 10000)
let sum = 0
for s in res {{ sum = sum + s }}
say sum
""",
        "8 concurrent local HTTP GETs across 4 workers",
    )

    for _, (path, _, code, _) in scripts.items():
        with open(path, "w") as f:
            f.write(code)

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

    def measure(cmd):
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
            "peak_rss_kb": measure_rss_kb(cmd),
        }

    git_sha = get_git_sha()
    results = {
        "binary": dragon_bin,
        "git_sha": git_sha,
        "platform": platform.platform(),
        "machine": platform.machine(),
        "build_flags": "Release (-O3 -DNDEBUG)",
        "max_workers": 4,
        "iterations": iterations,
        "warmup_runs": 1,
        "workloads": {},
    }
    lines = [
        f"Dragon Phase 5 M3 Concurrency Benchmarks (Iterations: {iterations}, Warm-up: 1, Max Workers: 4)",
        f"Platform: {platform.platform()} ({platform.machine()}) | Build: Release (-O3 -DNDEBUG) | Git SHA: {git_sha[:12]}",
        "",
        f"{'Workload':<26} {'Tree (ms)':>10} {'VM-O0 (ms)':>11} {'VM-O1 (ms)':>11} {'RSS (KB)':>10} {'Params'}",
        "-" * 102,
    ]
    for name, (path, flags, _, params) in scripts.items():
        c_tree = [dragon_bin, "--engine=tree"] + flags + [path]
        c_o0 = [dragon_bin, "--engine=vm", "-O0"] + flags + [path]
        c_o1 = [dragon_bin, "--engine=vm", "-O1"] + flags + [path]
        o_t = subprocess.check_output(c_tree, text=True)
        o_0 = subprocess.check_output(c_o0, text=True)
        o_1 = subprocess.check_output(c_o1, text=True)
        if not (o_t == o_0 == o_1):
            raise RuntimeError(f"Parity mismatch on {name}: {o_t!r} vs {o_0!r} vs {o_1!r}")
        r_t = measure(c_tree)
        r_0 = measure(c_o0)
        r_1 = measure(c_o1)
        results["workloads"][name] = {"parameters": params, "tree": r_t, "vm_o0": r_0, "vm_o1": r_1}
        rss = f"{r_1['peak_rss_kb']:.0f}" if r_1["peak_rss_kb"] is not None else "n/a"
        lines.append(f"{name:<26} {r_t['median_ms']:10.2f} {r_0['median_ms']:11.2f} {r_1['median_ms']:11.2f} {rss:>10} {params}")

    report = "\n".join(lines) + "\n"
    print(report, end="")
    with open(out_txt, "w") as f:
        f.write(report)
    with open(out_json, "w") as f:
        json.dump(results, f, indent=2)
finally:
    srv.shutdown()
    shutil.rmtree(tmp_dir, ignore_errors=True)
EOF
