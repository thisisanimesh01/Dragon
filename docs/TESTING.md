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
No production modules are excluded. These are separate metrics:

| Metric | Baseline at merge commit `e709f4f` |
|---|---:|
| GCC/gcovr line coverage | **75.5%** (`4,917 / 6,511`) |
| GCC/gcovr branch coverage | **41.2%** (`5,611 / 13,632`) |
| Codecov displayed coverage | **38.32%** |

The [Codecov dashboard](https://app.codecov.io/gh/thisisanimesh01/Dragon)
shows the live main-branch report. Its commit API reports `2,361` full hits,
`2,263` partial lines, `1,536` misses, and `6,160` tracked lines. The displayed
Codecov coverage is based on full hits over its tracked-line count:
`2,361 / 6,160` is approximately 38.33% (the API displays 38.32%). Partial
lines are reported separately rather than added to the hit numerator. The
gcovr XML has 2,271 branch-bearing lines with some, but not all, conditions
taken; Codecov reports 2,263 partial lines. In contrast, gcovr's line metric
counts a line as covered when it was executed, even if its branch conditions
are only partially covered.

The tracked-line counts also differ because the Cobertura report is parsed
differently: the gcovr XML contains `6,511` line records, including `21`
repeated records for `src/gc.h`. After deduplicating those, Codecov's
`6,160` tracked line numbers omit `330` closing-brace lines; all omitted
source lines were verified to be closing braces, for example `src/ast.cpp:13`.
Of those 330 lines, 266 have gcovr hits. On the shared tracked-line set,
gcovr reports 4,630 executed lines; Codecov classifies 2,361 as full hits and
2,263 as partial (4,624 total), a six-line difference. The report therefore
leaves a six-line classification difference unresolved; no cause is assumed.
This does not justify suppressing partial coverage. The GCC branch metric
remains the authoritative branch percentage above.

The API identifies Codecov's repository branch as `main`, matching GitHub's
default branch. No regression thresholds are configured.

The least-covered production modules are `ast.cpp` (26.5% lines / 16.7%
branches), `lsp.cpp` (49.7% / 22.6%), `stdlib_modules.cpp` (58.9% / 30.1%),
`value.cpp` (59.7% / 32.6%), and `builtins.cpp` (61.6% / 27.2%). All reported
production files have some executed lines, but these modules still have
substantial untested paths. Regression thresholds remain intentionally
deferred.

## Running Tests

```bash
make test         # Release build + CTest
make sanitizers   # Debug build + ASan + UBSan (+ LSan on Linux)
```
