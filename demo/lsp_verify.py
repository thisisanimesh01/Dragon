#!/usr/bin/env python3
import json
import os
import subprocess
import sys

dragon_bin = sys.argv[1]
demo_dir = sys.argv[2]
results_dir = os.path.join(demo_dir, "results")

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
    return json.loads(proc.stdout.read(cl).decode("utf-8"))

cases = [
    ("41_language_server_symbols", {"line": 8, "character": 5}, {"line": 8, "character": 5}),
    ("42_module_navigation", {"line": 3, "character": 17}, {"line": 3, "character": 17}),
    ("43_standard_library_intelligence", {"line": 4, "character": 16}, {"line": 4, "character": 16}),
    ("44_editor_navigation", {"line": 10, "character": 5}, {"line": 10, "character": 5}),
    ("45_editor_development_workflow", {"line": 4, "character": 17}, {"line": 4, "character": 17}),
]

p = subprocess.Popen([dragon_bin, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
ws_uri = "file://" + os.path.join(demo_dir, "test_cases")
p.stdin.write(frame({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"rootUri": ws_uri}}))
p.stdin.flush()
init_resp = read_msg(p)

req_id = 10
for name, hover_pos, def_pos in cases:
    path = os.path.join(demo_dir, "test_cases", f"{name}.drn")
    uri = "file://" + path
    with open(path, "r") as f:
        text = f.read()

    p.stdin.write(frame({"jsonrpc": "2.0", "method": "textDocument/didOpen",
                         "params": {"textDocument": {"uri": uri, "version": 1, "text": text}}}))
    p.stdin.flush()
    diag_msg = read_msg(p)

    req_id += 1
    p.stdin.write(frame({"jsonrpc": "2.0", "id": req_id, "method": "textDocument/documentSymbol",
                         "params": {"textDocument": {"uri": uri}}}))
    p.stdin.flush()
    sym_resp = read_msg(p)

    req_id += 1
    p.stdin.write(frame({"jsonrpc": "2.0", "id": req_id, "method": "textDocument/hover",
                         "params": {"textDocument": {"uri": uri}, "position": hover_pos}}))
    p.stdin.flush()
    hov_resp = read_msg(p)

    req_id += 1
    p.stdin.write(frame({"jsonrpc": "2.0", "id": req_id, "method": "textDocument/definition",
                         "params": {"textDocument": {"uri": uri}, "position": def_pos}}))
    p.stdin.flush()
    def_resp = read_msg(p)

    out_path = os.path.join(results_dir, f"{name}_lsp.json")
    with open(out_path, "w") as out_f:
        json.dump({
            "serverInfo": init_resp.get("result", {}).get("serverInfo"),
            "diagnostics": diag_msg.get("params", {}).get("diagnostics", []),
            "documentSymbol": sym_resp.get("result", []),
            "hover": hov_resp.get("result"),
            "definition": def_resp.get("result"),
        }, out_f, indent=2)

req_id += 1
p.stdin.write(frame({"jsonrpc": "2.0", "id": req_id, "method": "shutdown"}))
p.stdin.write(frame({"jsonrpc": "2.0", "method": "exit"}))
p.stdin.flush()
p.communicate(timeout=5)
print("[DEMO-LSP] Saved genuine LSP outputs for demos 41-43.")
