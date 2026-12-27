# Testing & Coverage

## Test Suites

1. **C++ Unit & Differential Parity Tests (`tests/unit_tests.cpp`)**:
   - 36 test cases covering Lexer, Parser, Semantic Analyzer, Runtime Types, Scopes, Control Flow, Functions, Closures, Exceptions (`try/catch/finally/throw`), Bytecode Verifier, Differential Tree-Walk vs VM Parity, Tracing GC, Package Manager, Debugger, Profiler, Formatter, Linter, and LSP JSON-RPC.
2. **Deterministic Structure-Aware Fuzz Smoke (`tests/fuzz_smoke.cpp`)**:
   - 3,000 deterministic seed iterations: 1,500 Lexer/Parser/Semantic inputs, 1,000 structure-aware `.drnc` bytecode mutations with recomputed FNV-1a checksums (exercising `verifyBytecodeModule` and `DragonVM`), and 500 `std/json` inputs.
3. **CLI & REPL Integration Tests (`tests/cli_tests.sh`)**:
   - `--version`, `--help`, `--check`, `--dump-tokens`, `--dump-ast`, `--dump-bytecode`, `--engine=vm`, `fmt --check`, `fmt --stdin`, `lint`, `--profile`, exit codes `2`–`5`, and REPL multiline/error recovery.

## GCC Coverage

Coverage is opt-in and uses GCC's `--coverage` instrumentation plus a pinned
gcovr version to produce a Codecov-compatible XML report. The dedicated
GitHub Actions workflow runs all CTest targets (`unit_tests`, `fuzz_smoke`,
and `cli_integration_tests`) before generating or uploading the report.

To reproduce the CI configuration locally (with GCC 13 and Python 3 installed):

```bash
python3 -m venv .venv
.venv/bin/python -m pip install gcovr==8.9
cmake -S . -B build-coverage \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=g++-13 \
  -DDRAGON_ENABLE_COVERAGE=ON \
  -DDRAGON_BUILD_TESTS=ON
cmake --build build-coverage --parallel
ctest --test-dir build-coverage --output-on-failure
.venv/bin/gcovr \
  --root . \
  --filter '^src/' \
  --gcov-executable gcov-13 \
  --xml-pretty \
  --output build-coverage/coverage.xml \
  --print-summary \
  build-coverage
```

The report includes line and branch coverage for production files under `src/`.
No production modules are excluded. The initial GCC 13 / gcovr 8.9 CI baseline
is **75.5% line coverage** (`4,917 / 6,511`) and **41.2% branch coverage**
(`5,611 / 13,632`). The [Codecov PR report](https://app.codecov.io/gh/thisisanimesh01/Dragon/pull/7)
contains the uploaded report.

The least-covered production modules are `ast.cpp` (26.5% lines / 16.7%
branches), `lsp.cpp` (49.7% / 22.6%), `stdlib_modules.cpp` (58.9% / 30.1%),
`value.cpp` (59.7% / 32.6%), and `builtins.cpp` (61.6% / 27.2%). All reported
production files have some executed lines, but these modules still have
substantial untested paths. Regression thresholds are intentionally deferred
until the baseline has been observed over normal development.

## Running Tests

```bash
make test         # Release build + CTest
make sanitizers   # Debug build + ASan + UBSan (+ LSan on Linux)
```
