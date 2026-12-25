# Dragon Implementation Roadmap

## Phase A: Core Language & Runtime Foundation (DRAGON-11 .. DRAGON-14)
1. **DRAGON-11**: Harden mixed `int64_t`/`double` ordering (`<`, `<=`, `>`, `>=`), iterative `toString()` & list destruction, active GC roots, UTF-8 validation, and NaN/Inf consistency.
2. **DRAGON-12**: Expand `docs/LANGUAGE_SPEC.md` with full v0.2.0 grammar, semantics, and conformance rules.
3. **DRAGON-13**: Implement `const`, compound assignments (`+=`, `-=`, `*=`, `/=`, `%=`), dictionaries (`{k: v}`), anonymous functions (`fn(x) { ... }`), default & variadic (`...args`) parameters, `in` membership, slicing (`seq[a:b]`), `try`/`catch`/`finally`/`throw`, `struct` records with methods, string interpolation (`"${expr}"`), and UTF-8 codepoint-aware string operations.
4. **DRAGON-14**: Implement `import` / `export` module system with canonical path resolution, caching, cycle detection, and `--root` / search-path containment.

## Phase B: Bytecode Compiler, Stack VM & GC (DRAGON-15 .. DRAGON-17)
5. **DRAGON-15**: Design Dragon Bytecode (`.drnc` versioned format), compiler from AST, constant pool deduplication, upvalue closure capture, exception table, and `--dump-bytecode` disassembler.
6. **DRAGON-16**: Implement stack-based VM (`--engine=vm`, `--engine=tree`), differential parity test harness, and explicit diagnostics for any unsupported construct.
7. **DRAGON-17**: Implement tracing mark-and-sweep GC (`Heap` + `GcObject` roots across VM stack, frames, globals, open upvalues, and tree-walk environments) with allocation accounting and `--gc-stats`.

## Phase C: Standard Library, Package Manager & Developer Tooling (DRAGON-18 .. DRAGON-24)
8. **DRAGON-18**: Modular stdlib (`math`, `strings`, `collections`, `json`, `path`, `fs`, `datetime`, `random`, `testing`) importable via `import "std/..."` while preserving global built-ins.
9. **DRAGON-19**: Local-first package manager (`dragon init/run/test/add/remove/install/list/build`, `dragon.toml`, `dragon.lock`).
10. **DRAGON-20 & 21**: Source-level CLI debugger (`dragon debug`) and opt-in profiler (`--profile`, `--profile-json`).
11. **DRAGON-22, 23, 24**: Formatter (`dragon fmt`), Linter (`dragon lint`), LSP server (`dragon lsp`) with JSON-RPC tests, and VS Code extension (`editors/vscode/`).

## Phase D: Validation, Benchmarks, Docs & Release Audit (DRAGON-25 .. DRAGON-33)
12. **DRAGON-25..33**: Benchmarks (Tree-walk vs VM vs Python3), fuzz harness, coverage, security audit (`SECURITY.md`), CI expansion, GitHub Pages docs (`docs/site/`), real-world demos, `PLACEMENT_READINESS.md`, and final release audit.
