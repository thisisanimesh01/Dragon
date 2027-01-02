#!/usr/bin/env bash
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
TEST_CASES_DIR="$SCRIPT_DIR/test_cases"
RESULTS_DIR="$SCRIPT_DIR/results"
DRAGON_BIN="${DRAGON_BIN:-$REPO_ROOT/build/dragon}"

if [ ! -x "$DRAGON_BIN" ]; then
    echo "Error: Dragon binary not found or not executable at: $DRAGON_BIN" >&2
    echo "Build it first with 'make release' or set DRAGON_BIN=/path/to/dragon." >&2
    exit 1
fi

mkdir -p "$RESULTS_DIR" "$SCRIPT_DIR/fixtures"

DEMO_HTTP_PID=""
DEMO_HTTP_URL_FILE="$SCRIPT_DIR/fixtures/http_url.txt"
cleanup_demo_fixtures() {
    if [ -n "$DEMO_HTTP_PID" ]; then
        kill "$DEMO_HTTP_PID" 2>/dev/null || true
        wait "$DEMO_HTTP_PID" 2>/dev/null || true
    fi
    rm -f "$DEMO_HTTP_URL_FILE"
}
trap cleanup_demo_fixtures EXIT INT TERM

if command -v python3 >/dev/null 2>&1; then
    python3 - "$DEMO_HTTP_URL_FILE" << 'PYEOF' &
import http.server, sys, os
url_file = sys.argv[1]
class DemoHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/metrics.csv":
            body = b"endpoint,latency_ms\n/a,10\n/b,20\n/c,30\n"
            ctype = "text/csv"
        else:
            body = b'{"service":"dragon-demo","ok":true}'
            ctype = "application/json"
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n) if n > 0 else b""
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, fmt, *args):
        pass

srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), DemoHandler)
with open(url_file, "w") as f:
    f.write(f"http://127.0.0.1:{srv.server_address[1]}\n")
srv.serve_forever()
PYEOF
    DEMO_HTTP_PID=$!
    for _ in $(seq 1 50); do
        if [ -s "$DEMO_HTTP_URL_FILE" ]; then break; fi
        sleep 0.05
    done
fi

shopt -s nullglob
test_files=("$TEST_CASES_DIR"/*.drn)
if [ ${#test_files[@]} -eq 0 ]; then
    echo "No .drn files found in $TEST_CASES_DIR" >&2
    exit 1
fi

expected_exit_for() {
    case "$1" in
        05_runtime_error_diagnostic) echo 5 ;;
        *) echo 0 ;;
    esac
}

extra_flags_for() {
    case "$1" in
        25_tcp_networking) echo "--allow-net-host 127.0.0.1" ;;
        26_http_client|30_api_data_processing|35_concurrent_api_processing|37_local_api_client) echo "--allow-http-host 127.0.0.1" ;;
        29_process_execution|40_system_and_security_validation) echo "--allow-exec /bin/echo" ;;
        *) echo "" ;;
    esac
}

total=0
parity_matches=0
parity_diffs=0
unexpected_failures=0

for drn_file in "${test_files[@]}"; do
    base_name="$(basename "$drn_file" .drn)"
    result_file="$RESULTS_DIR/${base_name}.txt"
    expected_exit="$(expected_exit_for "$base_name")"
    extra_flags="$(extra_flags_for "$base_name")"
    total=$((total + 1))

    # shellcheck disable=SC2086
    tree_out="$("$DRAGON_BIN" --engine=tree $extra_flags "$drn_file" 2>&1)"
    tree_exit=$?

    # shellcheck disable=SC2086
    vm_out="$("$DRAGON_BIN" --engine=vm -O0 $extra_flags "$drn_file" 2>&1)"
    vm_exit=$?

    # shellcheck disable=SC2086
    vm_o1_out="$("$DRAGON_BIN" --engine=vm -O1 $extra_flags "$drn_file" 2>&1)"
    vm_o1_exit=$?

    if [ "$tree_exit" -eq "$expected_exit" ] && [ "$vm_exit" -eq "$expected_exit" ] && [ "$vm_o1_exit" -eq "$expected_exit" ]; then
        if [ "$expected_exit" -eq 0 ]; then
            status_label="PASS"
        else
            status_label="EXPECTED_ERROR($expected_exit)"
        fi
    else
        status_label="UNEXPECTED_FAILURE(expected=$expected_exit, tree=$tree_exit, vm_o0=$vm_exit, vm_o1=$vm_o1_exit)"
        unexpected_failures=$((unexpected_failures + 1))
    fi

    if [ "$tree_exit" -eq "$vm_exit" ] && [ "$tree_exit" -eq "$vm_o1_exit" ] && \
       [ "$tree_out" = "$vm_out" ] && [ "$tree_out" = "$vm_o1_out" ]; then
        parity_status="MATCH"
        parity_matches=$((parity_matches + 1))
    elif [ "$tree_exit" -eq "$vm_exit" ] && [ "$tree_exit" -eq "$vm_o1_exit" ]; then
        parity_status="EXIT_MATCH_DIAGNOSTIC_DIFFER"
        parity_diffs=$((parity_diffs + 1))
    else
        parity_status="DIFFER"
        parity_diffs=$((parity_diffs + 1))
    fi

    {
        printf 'Test Case: %s.drn\n' "$base_name"
        printf 'Status: %s\n' "$status_label"
        printf 'Expected Exit Code: %d\n' "$expected_exit"
        printf 'Engine Parity: %s\n\n' "$parity_status"
        printf '=== Tree-Walk Engine (--engine=tree) ===\n'
        printf 'Exit Code: %d\n' "$tree_exit"
        printf 'Output:\n'
        if [ -n "$tree_out" ]; then
            printf '%s\n' "$tree_out"
        else
            printf '<empty>\n'
        fi
        printf '\n=== Bytecode VM Engine (--engine=vm -O0) ===\n'
        printf 'Exit Code: %d\n' "$vm_exit"
        printf 'Output:\n'
        if [ -n "$vm_out" ]; then
            printf '%s\n' "$vm_out"
        else
            printf '<empty>\n'
        fi
        printf '\n=== Bytecode VM Engine (--engine=vm -O1) ===\n'
        printf 'Exit Code: %d\n' "$vm_o1_exit"
        printf 'Output:\n'
        if [ -n "$vm_o1_out" ]; then
            printf '%s\n' "$vm_o1_out"
        else
            printf '<empty>\n'
        fi
    } > "$result_file"

    printf '[%s] %s.drn (status=%s, tree=%d, vm_o0=%d, vm_o1=%d, parity=%s) -> results/%s.txt\n' \
        "$base_name" "$base_name" "$status_label" "$tree_exit" "$vm_exit" "$vm_o1_exit" "$parity_status" "$base_name"
done

printf '\nRan %d demonstrations (%d engine parity matches, %d differences, %d unexpected failures).\n' \
    "$total" "$parity_matches" "$parity_diffs" "$unexpected_failures"

if [ -x "$(command -v python3)" ] && [ -f "$SCRIPT_DIR/lsp_verify.py" ]; then
    python3 "$SCRIPT_DIR/lsp_verify.py" "$DRAGON_BIN" "$SCRIPT_DIR"
fi

if [ "$unexpected_failures" -ne 0 ]; then
    exit 1
fi
