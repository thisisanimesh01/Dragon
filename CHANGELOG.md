# Changelog

## v0.2.0-rc1 (2026-12-25)
- **Runtime Hardening**: Exact `int64_t`/`double` ordering comparisons, iterative `toString()`, DAG-safe `equals()`, UTF-8 validation, `floor()`/`ceil()` bounds checks, cyclic container rejection, and environment cycle collection.
- **Language Features**: `const`, compound assignments (`+=`, `-=`, `*=`, `/=`, `%=`), maps (`{k: v}`), `fn` lambdas, default & variadic (`...args`) parameters, `in` membership, slicing (`[a:b]`), `try`/`catch`/`finally`/`throw`, `struct` with methods & `this`, string interpolation (`"${expr}"`), and UTF-8 string functions.
- **Modules & Stdlib**: Local `import`/`export` with canonical path containment & cycle detection; 10 stdlib modules (`std/math`, `std/strings`, `std/collections`, `std/json`, `std/path`, `std/fs`, `std/datetime`, `std/random`, `std/testing`, `std/io`).
- **Bytecode Compiler, Stack VM & Tracing GC**: `--engine=vm`, `--dump-bytecode`, `.drnc` versioned serialization, `GcHeap` mark-and-sweep collector, and differential parity tests.
- **Developer Ecosystem**: Local-first package manager (`dragon.toml`, `dragon.lock`), source-level debugger (`dragon debug`), opt-in profiler (`--profile`, `--profile-json`), formatter (`dragon fmt`), linter (`dragon lint`), LSP server (`dragon lsp`), and VS Code extension (`editors/vscode/`).

## v0.1.0 (2026-12-25)
- Initial complete C++17 tree-walk interpreter, formal spec, CMake/CTest suite, ASan/UBSan CI, and M1 benchmarks (PR #3).
