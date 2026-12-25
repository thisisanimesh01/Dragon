#!/usr/bin/env bash
set -euo pipefail

DRAGON_BIN="${1:-./build/dragon}"

echo "[CLI] Testing --version and --help..."
"$DRAGON_BIN" --version | grep -q "dragon 0.1.0"
"$DRAGON_BIN" --help | grep -q "Usage:"

echo "[CLI] Testing examples/hello.drn..."
HELLO_OUT=$("$DRAGON_BIN" examples/hello.drn)
echo "$HELLO_OUT" | grep -q "Dragon"
echo "$HELLO_OUT" | grep -q "mystical lands"

echo "[CLI] Testing --check, --dump-tokens, --dump-ast..."
"$DRAGON_BIN" --check examples/hello.drn
"$DRAGON_BIN" --dump-tokens examples/hello.drn | grep -q "KW_LET"
"$DRAGON_BIN" --dump-ast examples/hello.drn | grep -q "LetStmt(hero)"

echo "[CLI] Testing error exit codes..."
TMP_ERR=$(mktemp /tmp/dragon_err_XXXXXX.drn)
trap 'rm -f "$TMP_ERR"' EXIT

echo 'let x = @' > "$TMP_ERR"
set +e
"$DRAGON_BIN" "$TMP_ERR" 2>/dev/null
CODE=$?
set -e
test "$CODE" -eq 2

echo 'let x =' > "$TMP_ERR"
set +e
"$DRAGON_BIN" "$TMP_ERR" 2>/dev/null
CODE=$?
set -e
test "$CODE" -eq 3

echo 'return 1' > "$TMP_ERR"
set +e
"$DRAGON_BIN" "$TMP_ERR" 2>/dev/null
CODE=$?
set -e
test "$CODE" -eq 4

echo 'say 1 / 0' > "$TMP_ERR"
set +e
"$DRAGON_BIN" "$TMP_ERR" 2>/dev/null
CODE=$?
set -e
test "$CODE" -eq 5

echo "[CLI] Testing REPL persistence, multiline, and error recovery..."
REPL_OUT=$(printf "let x = 10\ndef add(a, b) {\nreturn a + b\n}\n1 / 0\nsay add(x, 5)\n:quit\n" | "$DRAGON_BIN" --repl 2>/dev/null)
echo "$REPL_OUT" | grep -q "15"

echo "[CLI] All CLI and REPL integration tests passed."
