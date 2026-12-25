#!/usr/bin/env bash
set -euo pipefail

echo "=== 1. Building Dragon ==="
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build --parallel >/dev/null
./build/dragon --version

echo ""
echo "=== 2. Tree-Walk vs Bytecode VM Ecosystem Demo ==="
./build/dragon --engine=tree examples/ecosystem_demo.drn
./build/dragon --engine=vm --gc-stats examples/ecosystem_demo.drn

echo ""
echo "=== 3. Bytecode Disassembly & Profiler ==="
./build/dragon --dump-bytecode examples/factorial.drn | head -n 12
./build/dragon --profile examples/factorial.drn >/dev/null

echo ""
echo "=== 4. Formatter & Linter ==="
./build/dragon fmt --check examples/factorial.drn
./build/dragon lint examples/factorial.drn

echo ""
echo "=== 5. Source-Aware Error Diagnostics ==="
set +e
./build/dragon examples/error_demo.drn
EXIT_CODE=$?
set -e
echo "Exit code: $EXIT_CODE"
