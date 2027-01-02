# Dragon Programming Language

Dragon (`.drn`) is a dynamically typed, lexically scoped, general-purpose programming language implemented in C++17 with a reference AST tree-walk interpreter, a stack-based bytecode virtual machine, a tracing mark-and-sweep garbage collector, a modular standard library, a local-first package manager, and developer tooling (debugger, profiler, formatter, linter, LSP server, and VS Code extension).

## Version and Maturity Status

- **Version**: `v0.4.0` (Stable release within documented scope; GCC 13 coverage at candidate `d30c6fd`: `86.9%` line / `48.5%` branch)
- **Default Engine**: Tree-walk reference interpreter (`--engine=tree`, `-O0`)
- **Bytecode VM**: Stack-based VM (`--engine=vm`, `-O0`/`-O1`, native local `.drn` module execution, passing differential parity, fuzz, & sanitizer suites)
- **Supported Platforms**: macOS (ARM64/Clang), Linux (x86_64 GCC/Clang, ASan+UBSan+LSan, ThreadSanitizer), Windows (MSVC Release)
- **Subsystems**:
  - **STABLE**: Lexer, Parser, AST, Semantic Analyzer, Tree-Walk Interpreter, Runtime Safety Limits & Capability Guards, Standard Library Modules (`std/math`, `std/strings`, `std/collections`, `std/json`, `std/path`, `std/fs`, `std/datetime`, `std/random`, `std/testing`, `std/io`, `std/bytes`, `std/encoding`, `std/csv`, `std/regex`, `std/statistics`, `std/net`, `std/http`, `std/system`, `std/process`), CLI/REPL, CMake/CTest/Sanitizers, Formatter (`dragon fmt`), Linter (`dragon lint`)
  - **EXPERIMENTAL / SCOPED**: `std/task` & `std/channel` (isolated worker pool, cooperative cancellation, synchronous worker I/O), Bytecode VM (`--engine=vm`, default remains `tree`; precompiled `.drnc` disk module loading is deferred), Tracing GC (`GcHeap`), Package Manager (local path dependencies & lockfiles; no remote registry), LSP & VS Code extension (stdio JSON-RPC client, VSIX packaged in CI; manual IDE host run not performed)

## Quick Start

```bash
make test
./build/dragon examples/ecosystem_demo.drn
./build/dragon --engine=vm examples/ecosystem_demo.drn
```

## Language Features

- **Declarations**: `let` (mutable), `const` (immutable), `def` (functions with defaults & `...variadic`), `fn` (lambdas & `=>`), `struct` (records & `this` methods)
- **Types**: `int` (`int64_t`), `float` (`double`), `bool`, `string` (UTF-8 + `"${expr}"` interpolation), `null`, `list`, `map` (`{k: v}`), `function`, `struct`, `module`
- **Operators & Control Flow**: `+ - * / %`, `+= -= *= /= %=`, `< <= > >= == != in`, `&& || !`, slicing `[a:b]`, `if/else if/else`, `while`, `for ... in ...`, `break`, `continue`, `try/catch/finally/throw`
- **Modules & Stdlib**: `import` / `export` with canonical path containment (`--sandbox-root`), deny-by-default capability flags (`--allow-net`, `--allow-http`, `--allow-env`, `--allow-process`), and 21 stdlib modules (`std/math`, `std/strings`, `std/collections`, `std/json`, `std/path`, `std/fs`, `std/datetime`, `std/random`, `std/testing`, `std/io`, `std/bytes`, `std/encoding`, `std/csv`, `std/regex`, `std/statistics`, `std/net`, `std/http`, `std/system`, `std/process`, plus experimental `std/task` and `std/channel`)

## Developer Toolchain

```bash
dragon --engine=vm file.drn     # Run on Stack Bytecode VM
dragon --dump-bytecode file.drn # Disassemble bytecode
dragon --profile file.drn       # Opt-in VM profiler
dragon debug file.drn           # Interactive source-level debugger
dragon fmt [--check] file.drn   # Canonical formatter
dragon lint file.drn            # Static linter
dragon lsp                      # Language Server Protocol (stdio)
dragon init my_app              # Scaffold project (dragon.toml)
```

## Testing & Verification

[![Codecov](https://codecov.io/gh/thisisanimesh01/Dragon/branch/main/graph/badge.svg)](https://app.codecov.io/gh/thisisanimesh01/Dragon)

```bash
make test         # Release build + CTest (unit_tests, fuzz_smoke, cli_integration_tests)
make sanitizers   # Debug build + ASan + UBSan (+ LeakSanitizer on Linux)
```

## Documentation

- [Language Specification](docs/LANGUAGE_SPEC.md)
- [Architecture & Mermaid Diagrams](docs/ARCHITECTURE.md)
- [Standard Library Reference](docs/STANDARD_LIBRARY.md)
- [CLI Reference](docs/CLI_REFERENCE.md)
- [Benchmarks](docs/BENCHMARKS.md)
- [Placement & Interview Readiness](docs/PLACEMENT_READINESS.md)
- [Security Policy](SECURITY.md) | [Contributing](CONTRIBUTING.md) | [Changelog](CHANGELOG.md)

## License

MIT License. See [LICENSE](LICENSE).
