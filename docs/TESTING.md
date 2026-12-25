# Testing & Coverage

## Test Suites

1. **C++ Unit & Differential Parity Tests (`tests/unit_tests.cpp`)**:
   - 36 test cases covering Lexer, Parser, Semantic Analyzer, Runtime Types, Scopes, Control Flow, Functions, Closures, Exceptions (`try/catch/finally/throw`), Bytecode Verifier, Differential Tree-Walk vs VM Parity, Tracing GC, Package Manager, Debugger, Profiler, Formatter, Linter, and LSP JSON-RPC.
2. **Deterministic Structure-Aware Fuzz Smoke (`tests/fuzz_smoke.cpp`)**:
   - 3,000 deterministic seed iterations: 1,500 Lexer/Parser/Semantic inputs, 1,000 structure-aware `.drnc` bytecode mutations with recomputed FNV-1a checksums (exercising `verifyBytecodeModule` and `DragonVM`), and 500 `std/json` inputs.
3. **CLI & REPL Integration Tests (`tests/cli_tests.sh`)**:
   - `--version`, `--help`, `--check`, `--dump-tokens`, `--dump-ast`, `--dump-bytecode`, `--engine=vm`, `fmt --check`, `fmt --stdin`, `lint`, `--profile`, exit codes `2`–`5`, and REPL multiline/error recovery.

## Measured Code Coverage (`llvm-cov`)

Measured with Clang `-fprofile-instr-generate -fcoverage-mapping` across `unit_tests`, `fuzz_smoke`, and `cli_integration_tests` (`src/`):
- **Total**: **75.61% lines** (`6,585 / 8,709`), **88.78% functions** (`435 / 490`), **71.19% regions**, **61.32% branches**.
- Key modules: `semantic.cpp` (96.27% lines), `parser.cpp` (90.08% lines), `compiler.cpp` (87.99% lines), `lexer.cpp` (84.98% lines), `devtools.cpp` (84.98% lines), `gc.cpp` (84.09% lines), `diagnostic.cpp` (83.54% lines), `interpreter.cpp` (79.85% lines), `bytecode.cpp` (77.00% lines), `vm.cpp` (75.79% lines).
- Lower-coverage areas: `ast.cpp` (`dumpAst` 27.43%), `lsp.cpp` (`run()` stdio loop 53.05%), `stdlib_modules.cpp` (60.67%).

## Running Tests

```bash
make test         # Release build + CTest
make sanitizers   # Debug build + ASan + UBSan (+ LSan on Linux)
```
