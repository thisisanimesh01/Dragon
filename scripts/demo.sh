#!/usr/bin/env bash
set -euo pipefail

echo "=== 1. Building Dragon (Release) ==="
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build --parallel >/dev/null
./build/dragon --version

echo ""
echo "=== 2. Arithmetic & Precedence ==="
./build/dragon examples/arithmetic.drn

echo ""
echo "=== 3. Dynamic Values, Variables, Scope Isolation & Loops ==="
./build/dragon examples/control_flow.drn

echo ""
echo "=== 4. Functions & Recursion (Factorial & Fibonacci) ==="
./build/dragon examples/factorial.drn
./build/dragon examples/fibonacci.drn

echo ""
echo "=== 5. Lists, Sorting & Binary Search ==="
./build/dragon examples/lists_sorting_search.drn

echo ""
echo "=== 6. Token & AST Inspection ==="
./build/dragon --dump-tokens examples/factorial.drn | head -n 8
./build/dragon --dump-ast examples/factorial.drn | head -n 10

echo ""
echo "=== 7. Source-Aware Error Diagnostics ==="
set +e
./build/dragon examples/error_demo.drn
EXIT_CODE=$?
set -e
echo "Exit code: $EXIT_CODE"
