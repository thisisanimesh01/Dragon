#!/usr/bin/env bash
set -euo pipefail

DRAGON_BIN="${1:-./build/dragon}"
ITERATIONS="${2:-10}"
OUT_JSON="${3:-benchmarks/system_results.json}"
OUT_TXT="${4:-benchmarks/system_results.txt}"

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
        body = b'{"status":"ok","items":[1,2,3,4,5]}'
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, fmt, *args):
        pass

srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), BenchHandler)
port = srv.server_address[1]
t = threading.Thread(target=srv.serve_forever, daemon=True)
t.start()

tmp_dir = tempfile.mkdtemp(prefix="dragon_sys_bench_")
try:
    scripts = {}

    scripts["tcp_loopback_throughput"] = (
        os.path.join(tmp_dir, "tcp.drn"),
        ["--allow-net-host", "127.0.0.1"],
        """import "std/net" as net
import "std/strings" as s
let srv = net.listen("127.0.0.1", 0)
let p = net.listener_port(srv)
let cli = net.connect("127.0.0.1", p, 2000)
let acc = net.accept(srv, 2000)
let payload = s.repeat("A", 1024)
let total = 0
for i in range(50) {
    net.send(cli, payload)
    total = total + len(net.recv(acc, 1024, 2000))
}
net.close(cli)
net.close(acc)
net.close(srv)
say total
""",
        "50 x 1024 B loopback TCP send+recv",
    )

    scripts["http_local_latency"] = (
        os.path.join(tmp_dir, "http.drn"),
        ["--allow-http-host", "127.0.0.1"],
        f"""import "std/http" as http
let total = 0
for i in range(10) {{
    let r = http.get("http://127.0.0.1:{port}/")
    total = total + r["status"]
}}
say total
""",
        "10 local loopback HTTP GET requests",
    )

    fs_target = os.path.join(tmp_dir, "fs_bench.bin")
    scripts["fs_binary_io"] = (
        os.path.join(tmp_dir, "fs.drn"),
        ["--sandbox-root", tmp_dir],
        f"""import "std/fs" as fs
import "std/bytes" as b
import "std/strings" as s
let data = b.from_utf8(s.repeat("0123456789abcdef", 4096))
fs.write_atomic("{fs_target}", data)
let read_back = fs.read_bytes("{fs_target}")
fs.remove("{fs_target}")
say b.len(read_back)
""",
        "64 KiB atomic write + binary read + remove",
    )

    scripts["process_bounded_run"] = (
        os.path.join(tmp_dir, "proc.drn"),
        ["--allow-exec", "/bin/echo"],
        """import "std/process" as proc
let total = 0
for i in range(10) {
    let r = proc.run("/bin/echo", ["dragon"], {"timeout_ms": 2000})
    total = total + len(r["stdout"])
}
say total
""",
        "10 bounded /bin/echo spawns (no shell)",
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
        for _ in range(2):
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
        "iterations": iterations,
        "warmup_runs": 2,
        "workloads": {},
    }
    lines = [
        f"Dragon Phase 5 M2 System & Networking Benchmarks (Iterations: {iterations}, Warm-up: 2)",
        f"Platform: {platform.platform()} ({platform.machine()}) | Build: Release (-O3 -DNDEBUG) | Git SHA: {git_sha[:12]}",
        "",
        f"{'Workload':<25} {'Tree (ms)':>10} {'VM-O0 (ms)':>11} {'VM-O1 (ms)':>11} {'RSS (KB)':>10} {'Params'}",
        "-" * 96,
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
        lines.append(f"{name:<25} {r_t['median_ms']:10.2f} {r_0['median_ms']:11.2f} {r_1['median_ms']:11.2f} {rss:>10} {params}")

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
