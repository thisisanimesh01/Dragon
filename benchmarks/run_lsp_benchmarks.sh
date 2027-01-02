#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DRAGON_BIN="${1:-$ROOT_DIR/build/dragon}"

if [ ! -x "$DRAGON_BIN" ]; then
    echo "Error: dragon binary not found at $DRAGON_BIN" >&2
    exit 1
fi

python3 - "$DRAGON_BIN" "$ROOT_DIR/benchmarks" <<'PY'
import json
import os
import platform
import resource
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

dragon_bin = sys.argv[1]
out_dir = sys.argv[2]

def frame(obj):
    body = json.dumps(obj, separators=(",", ":")).encode("utf-8")
    return b"Content-Length: " + str(len(body)).encode("ascii") + b"\r\n\r\n" + body

def read_msg(proc):
    headers = {}
    while True:
        line = proc.stdout.readline()
        if not line:
            return None
        s = line.decode("ascii", errors="replace").strip()
        if s == "":
            break
        if ":" in s:
            k, v = s.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    cl = int(headers.get("content-length", "0"))
    if cl <= 0:
        return None
    body = proc.stdout.read(cl)
    return json.loads(body.decode("utf-8"))

def make_doc(n_funcs):
    lines = ['import "std/math" as m', 'struct Box { val }']
    for i in range(n_funcs):
        lines.append(f"def fn_{i}(a, b) {{")
        lines.append(f"    let t = a + b + {i}")
        lines.append(f"    return m.abs(t)")
        lines.append("}")
    lines.append("let final_val = fn_0(1, 2)")
    return "\n".join(lines) + "\n"

# Measure startup + shutdown
startup_times = []
for _ in range(10):
    t0 = time.perf_counter()
    p = subprocess.Popen([dragon_bin, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}}))
    p.stdin.flush()
    _ = read_msg(p)
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 2, "method": "shutdown"}))
    p.stdin.write(frame({"jsonrpc": "2.0", "method": "exit"}))
    p.stdin.flush()
    p.communicate(timeout=5)
    startup_times.append((time.perf_counter() - t0) * 1000.0)

# Create synthetic workspace (small=10, medium=100, large=400 funcs)
tmp_ws = tempfile.mkdtemp(prefix="dragon_lsp_bench_")
try:
    for idx in range(20):
        with open(os.path.join(tmp_ws, f"mod_{idx}.drn"), "w") as f:
            f.write(make_doc(10))

    p = subprocess.Popen([dragon_bin, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    # Workspace indexing (initialize with rootUri)
    t0 = time.perf_counter()
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"rootUri": "file://" + tmp_ws}}))
    p.stdin.flush()
    _ = read_msg(p)
    ws_index_ms = (time.perf_counter() - t0) * 1000.0

    results = {
        "hardware": platform.machine(),
        "os": platform.system(),
        "startup_median_ms": round(statistics.median(startup_times), 3),
        "workspace_index_20_files_ms": round(ws_index_ms, 3),
        "workloads": {}
    }

    req_id = 10
    for label, n_funcs in [("small_10_funcs", 10), ("medium_100_funcs", 100), ("large_400_funcs", 400)]:
        doc_text = make_doc(n_funcs)
        uri = "file://" + os.path.join(tmp_ws, f"bench_{label}.drn")

        # didOpen
        t0 = time.perf_counter()
        p.stdin.write(frame({"jsonrpc": "2.0", "method": "textDocument/didOpen",
                             "params": {"textDocument": {"uri": uri, "version": 1, "text": doc_text}}}))
        p.stdin.flush()
        _ = read_msg(p)  # publishDiagnostics
        open_ms = (time.perf_counter() - t0) * 1000.0

        # didChange (10 iterations)
        change_times = []
        for it in range(10):
            mod_text = doc_text + f"// edit {it}\n"
            t0 = time.perf_counter()
            p.stdin.write(frame({"jsonrpc": "2.0", "method": "textDocument/didChange",
                                 "params": {"textDocument": {"uri": uri, "version": it + 2},
                                            "contentChanges": [{"text": mod_text}]}}))
            p.stdin.flush()
            _ = read_msg(p)
            change_times.append((time.perf_counter() - t0) * 1000.0)

        # completion (10 iterations)
        comp_times = []
        for _ in range(10):
            req_id += 1
            t0 = time.perf_counter()
            p.stdin.write(frame({"jsonrpc": "2.0", "id": req_id, "method": "textDocument/completion",
                                 "params": {"textDocument": {"uri": uri}, "position": {"line": 2, "character": 12}}}))
            p.stdin.flush()
            _ = read_msg(p)
            comp_times.append((time.perf_counter() - t0) * 1000.0)

        # definition (10 iterations)
        def_times = []
        last_line = len(doc_text.splitlines()) - 1
        for _ in range(10):
            req_id += 1
            t0 = time.perf_counter()
            p.stdin.write(frame({"jsonrpc": "2.0", "id": req_id, "method": "textDocument/definition",
                                 "params": {"textDocument": {"uri": uri}, "position": {"line": last_line, "character": 17}}}))
            p.stdin.flush()
            _ = read_msg(p)
            def_times.append((time.perf_counter() - t0) * 1000.0)

        results["workloads"][label] = {
            "bytes": len(doc_text.encode("utf-8")),
            "lines": len(doc_text.splitlines()),
            "didOpen_ms": round(open_ms, 3),
            "didChange_median_ms": round(statistics.median(change_times), 3),
            "completion_median_ms": round(statistics.median(comp_times), 3),
            "definition_median_ms": round(statistics.median(def_times), 3),
        }

    req_id += 1
    p.stdin.write(frame({"jsonrpc": "2.0", "id": req_id, "method": "shutdown"}))
    p.stdin.write(frame({"jsonrpc": "2.0", "method": "exit"}))
    p.stdin.flush()
    p.communicate(timeout=5)
    ru = resource.getrusage(resource.RUSAGE_CHILDREN)
    # macOS ru_maxrss is bytes; Linux is KiB
    rss_mb = (ru.ru_maxrss / (1024 * 1024)) if platform.system() == "Darwin" else (ru.ru_maxrss / 1024.0)
    results["peak_child_rss_mb"] = round(rss_mb, 2)

    with open(os.path.join(out_dir, "lsp_results.json"), "w") as jf:
        json.dump(results, jf, indent=2)

    lines = [
        "Dragon LSP Benchmark Results",
        f"OS: {results['os']} ({results['hardware']})",
        f"Startup median: {results['startup_median_ms']} ms",
        f"Workspace index (20 files): {results['workspace_index_20_files_ms']} ms",
        f"Peak child RSS: {results['peak_child_rss_mb']} MiB",
        "",
    ]
    for k, v in results["workloads"].items():
        lines.append(
            f"- {k} ({v['lines']} lines, {v['bytes']} B): "
            f"didOpen={v['didOpen_ms']} ms, didChange_med={v['didChange_median_ms']} ms, "
            f"completion_med={v['completion_median_ms']} ms, definition_med={v['definition_median_ms']} ms"
        )
    txt = "\n".join(lines) + "\n"
    with open(os.path.join(out_dir, "lsp_results.txt"), "w") as tf:
        tf.write(txt)
    print(txt)
finally:
    shutil.rmtree(tmp_ws, ignore_errors=True)
PY
