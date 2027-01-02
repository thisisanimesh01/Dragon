#!/usr/bin/env bash
set -euo pipefail

DRAGON_BIN="${1:-./build/dragon}"

echo "[CLI] Testing --version and --help..."
"$DRAGON_BIN" --version | grep -q "dragon 0.4.0"
"$DRAGON_BIN" --help | grep -q "Usage:"

echo "[CLI] Testing examples/hello.drn (Tree-Walk & VM)..."
HELLO_OUT=$("$DRAGON_BIN" examples/hello.drn)
echo "$HELLO_OUT" | grep -q "Dragon"
echo "$HELLO_OUT" | grep -q "mystical lands"
HELLO_VM_OUT=$("$DRAGON_BIN" --engine=vm examples/hello.drn)
test "$HELLO_OUT" = "$HELLO_VM_OUT"

echo "[CLI] Testing --check, --dump-tokens, --dump-ast, --dump-bytecode..."
"$DRAGON_BIN" --check examples/hello.drn
"$DRAGON_BIN" --dump-tokens examples/hello.drn | grep -q "KW_LET"
"$DRAGON_BIN" --dump-ast examples/hello.drn | grep -q "LetStmt(hero)"
"$DRAGON_BIN" --dump-bytecode examples/hello.drn | grep -q "OP_DEFINE_GLOBAL"

echo "[CLI] Testing fmt --check, fmt --stdin, lint, and --profile..."
"$DRAGON_BIN" fmt --check examples/factorial.drn
printf "if true{\nsay 1\n}\n" | "$DRAGON_BIN" fmt --stdin | grep -q "    say 1"
"$DRAGON_BIN" lint examples/factorial.drn >/dev/null
"$DRAGON_BIN" --profile examples/factorial.drn >/dev/null 2>&1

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

echo "[CLI] Verifying VS Code extension uses safe non-shell execution (no sendText or shell: true)..."
! grep -rn "sendText\|shell:\s*true" editors/vscode/extension.js editors/vscode/src/
grep -q "shell: false" editors/vscode/src/runner.js

echo "[CLI] Testing Phase 5 M2 deny-by-default and permission flags..."
TMP_PERM=$(mktemp /tmp/dragon_perm_XXXXXX.drn)
trap 'rm -f "$TMP_ERR" "$TMP_PERM"' EXIT
echo 'import "std/system" as sys
say sys.env("PATH") != null' > "$TMP_PERM"
set +e
"$DRAGON_BIN" "$TMP_PERM" 2>/dev/null
CODE=$?
set -e
test "$CODE" -eq 5
"$DRAGON_BIN" --allow-env "$TMP_PERM" | grep -q "true"

echo 'import "std/fs" as fs
say fs.exists(".")' > "$TMP_PERM"
set +e
"$DRAGON_BIN" --deny-fs "$TMP_PERM" 2>/dev/null
CODE=$?
set -e
test "$CODE" -eq 5

echo "[CLI] Testing dragon lsp stdio JSON-RPC handshake..."
LSP_INIT='{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}'
LSP_SHUT='{"jsonrpc":"2.0","id":2,"method":"shutdown"}'
LSP_EXIT='{"jsonrpc":"2.0","method":"exit"}'
LSP_OUT=$(printf "Content-Length: %d\r\n\r\n%sContent-Length: %d\r\n\r\n%sContent-Length: %d\r\n\r\n%s" \
    "${#LSP_INIT}" "$LSP_INIT" "${#LSP_SHUT}" "$LSP_SHUT" "${#LSP_EXIT}" "$LSP_EXIT" | "$DRAGON_BIN" lsp 2>/dev/null)
echo "$LSP_OUT" | grep -q "semanticTokensProvider"
echo "$LSP_OUT" | grep -q "dragon-lsp"

echo "[CLI] All CLI and REPL integration tests passed."
