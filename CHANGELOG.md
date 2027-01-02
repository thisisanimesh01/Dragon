# Changelog

## Unreleased — Dragon v0.4.0 Release Candidate (Phase 5 M4 Acceptance)
- **Standard Library Expansion (21 Modules)**:
  - **Stable / Core Data & System**: `std/bytes`, `std/encoding`, `std/csv`, `std/regex` (Thompson NFA), `std/statistics`, `std/net`, `std/http` (`libcurl`/`WinHTTP` with TLS verification), `std/system`, `std/process` (non-shell), expanded `std/fs`, `std/path`, `std/strings`, `std/collections`, `std/math`, `std/json`.
  - **Experimental Concurrency**: `std/task` and `std/channel` with isolated worker contexts, deep-copied transferable values, 32 MiB aggregate buffered memory cap, awaited-task pruning, cooperative cancellation, and `--max-workers <n>`.
- **Security & Hardening**: Deny-by-default `RuntimePermissions` (`--allow-net`, `--allow-http`, `--allow-env`, `--allow-process`, `--read-only-fs`, `--deny-fs`) enforced identically across tree-walk and VM `-O0`/`-O1`; parent-side `argv`/`envp` preparation before `fork()` in `std/process`.
- **Verification**: 48 unit tests, 45,500 deterministic fuzz/differential iterations, 40 demonstrations across 3 engines, ASan/UBSan/LSan clean, ThreadSanitizer CI + local clean.

## Unreleased (Phase 5 M3 — Experimental Concurrency)
- **Isolated Task & Channel Modules (21 modules total)**: Added experimental `std/task` (`spawn`, `await`, `await_all`, `status`, `cancel`, `is_cancelled`) and `std/channel` (`create`, `send`, `receive`, `try_send`, `try_receive`, `close`, `is_closed`) in `src/stdlib_concurrency.h/cpp`.
- **Isolation & Safety**: Worker tasks execute `"module::export"` entries in isolated `Interpreter`/`DragonVM` instances with inherited `RuntimePermissions`, deep-copied transferable values (rejecting closures/cyclic/native handles), bounded 4-worker pool, cooperative cancellation, and `thread_local` RNG in `std/random`.
- **Verification**: Added `phase5_m3_concurrency_task_and_channel`, expanded `fuzz_smoke` to 35,500 iterations, verified under ThreadSanitizer (`-DDRAGON_ENABLE_TSAN=ON`) and ASan+UBSan, added concurrency benchmarks (`benchmarks/run_concurrency_benchmarks.sh`), and added demos `31`–`35`.

## Unreleased (Phase 5 M2)
- **Capability & Permission Model**: Added deny-by-default `RuntimePermissions` (`--allow-net`, `--allow-net-host`, `--allow-http`, `--allow-http-host`, `--allow-env`, `--allow-process`, `--allow-exec`, `--read-only-fs`, `--deny-fs`) enforced consistently across tree-walk and VM `-O0`/`-O1`.
- **New Standard Library Modules (19 total)**: Added `std/net` (bounded synchronous TCP sockets & loopback listeners with RAII cleanup), `std/http` (bounded HTTP/HTTPS client via `libcurl`/`WinHTTP` with TLS verification & redirect permission checks), `std/system`, and `std/process` (non-shell child execution with timeout & output bounds) in `src/stdlib_system.h/cpp`.
- **Expanded `std/fs` & `std/path`**: Added `read_bytes`, `write_bytes`, `write_atomic`, `is_file`, `is_dir`, `is_symlink`, `stat`, `copy`, `rename`, `mkdir`, `list_dir`, `remove`, `remove_dir`, `temp_file`, `temp_dir`, plus `path.normalize`, `resolve`, `relative`, `is_abs`, `stem`.
- **Verification**: Added `phase5_m2_net_http_fs_system_process`, expanded `fuzz_smoke` to 30,500 deterministic iterations, added local system/networking benchmarks (`benchmarks/run_system_benchmarks.sh`), and added demos `25`–`30`.

## Unreleased (Phase 5 M1)
- **New Standard Library Modules (15 total)**: Added `std/bytes`, `std/encoding` (Base64, Hex, URL), `std/csv` (bounded RFC 4180 parser & serializer), `std/regex` (bounded linear-time Thompson NFA), and `std/statistics` (Welford variance/stddev & linear-interpolation percentiles) in `src/stdlib_data.h/cpp`.
- **Existing Module Improvements & Fixes**: Added `std/strings` (`repeat`, `pad_left`, `pad_right`, `split_lines`), `std/collections` (`sort_by`, `unique`, `group_by`, `frequencies`, and `std::stable_sort` in `sort()`), and `std/math` (`exp`, `gcd`, `lcm`). Fixed `std/json::stringify` to reject cyclic lists/maps and `std/math::round` to reject non-finite or out-of-range floats.
- **Verification**: Added `phase5_m1_data_stdlib_and_improvements` and `phase5_m1_acceptance_edge_cases` unit/3-way parity tests, single-pass $O(N \cdot M)$ Thompson NFA `findNext` + 16 MiB `replace()` output cap, CSV 1,000-column and 16 MiB output bounds, `statistics` overflow checks, expanded `fuzz_smoke` to 26,500 deterministic iterations, added 8 data-processing benchmarks (`benchmarks/run_data_benchmarks.sh`), and verified demos `20`–`24`.

## v0.3.0 (2027-01-01)
- **Release Scope**: Promoted Phase 4 compiler and VM performance optimizations (candidate `c617a25`). Defaults remain `--engine=tree` and `-O0`; `--engine=vm`, `-O1`, Tracing GC, local-only Package Manager, and LSP/VS Code extension retain their documented experimental/scoped labels.
- **Bytecode Compiler Optimization (M1)**: Added `-O0`/`-O1` optimization pipeline (`src/optimizer.h/cpp`), pure literal constant folding, conservative `const` propagation, constant-condition simplification, DCE, peephole/stack-op cleanup, jump threading, bitwise-exact constant-pool deduplication, and `--opt-stats` (PR #21).
- **VM Execution & Memory Optimization (M2)**: Eliminated per-instruction `SourceSpan` copies, added in-place `int64_t` arithmetic/comparison fast paths, pre-reserved `stack_`/`frames_`, and added opt-in `totalAllocations`/`peakBytesAllocated`/`callsExecuted` instrumentation — achieving 2.0x–3.9x VM speedups on M1 benchmarks (PR #23).
- **Benchmarking & Release Acceptance (M3)**: Added isolated `v0.2.0` vs current 9-workload benchmark & macOS peak RSS matrix (`docs/BENCHMARKS.md`, `benchmarks/results.json`), fast-path fallback & `SourceSpan`/version compatibility tests, 20,500-iteration 3-way differential fuzzing, and demos `17`–`19`. Defaults remain `--engine=tree` and `-O0`.

## v0.2.0 (2027-01-01)
- **Stable Release Scope**: Promoted Dragon `v0.2.0-rc1` to `v0.2.0` following Phase 3 M1–M3 runtime stabilization, VM module hardening, and reliability acceptance (candidate `b8aff13`). Tree-walk remains the default engine; Bytecode VM, Tracing GC, local-only Package Manager, and LSP/VS Code extension retain their documented experimental/scoped labels.
- **Runtime Stabilization (M1)**: Fixed VM `OP_SLICE` non-integer bounds crash, `&&`/`||` boolean normalization parity, re-entrant callback exception unwinding (`VmThrownSignal` + `minFrameDepth`), VM call-stack `filename:line` diagnostics, and `Value::toString()` cycle guards across `List`/`Map`/`StructInstance`.
- **VM Module System Hardening (M2)**: Replaced `loadedModules_.back()` ownership with explicit per-closure `const BytecodeModule*` and `std::shared_ptr<Environment>` (`moduleEnv`), added VM-native bytecode compilation & execution for local `.drn` modules (`DragonVM::loadVmModule`), isolated module-local globals, and fixed dangling `VmFrame&` across `OP_IMPORT`.
- **Reliability & Release Acceptance (M3)**: Hardened LSP `Content-Length` parsing against malformed/oversized headers, expanded `fuzz_smoke` to 10,500 deterministic iterations (including differential fuzzing), expanded `demo/` to 10 executable demonstrations, and verified cross-platform CI + sanitizers.

## v0.2.0-rc1 (2026-12-25)
- **Runtime Hardening**: Exact `int64_t`/`double` ordering comparisons, iterative `toString()`, DAG-safe `equals()`, UTF-8 validation, `floor()`/`ceil()` bounds checks, cyclic container rejection, and environment cycle collection.
- **Language Features**: `const`, compound assignments (`+=`, `-=`, `*=`, `/=`, `%=`), maps (`{k: v}`), `fn` lambdas, default & variadic (`...args`) parameters, `in` membership, slicing (`[a:b]`), `try`/`catch`/`finally`/`throw`, `struct` with methods & `this`, string interpolation (`"${expr}"`), and UTF-8 string functions.
- **Modules & Stdlib**: Local `import`/`export` with canonical path containment & cycle detection; 10 stdlib modules (`std/math`, `std/strings`, `std/collections`, `std/json`, `std/path`, `std/fs`, `std/datetime`, `std/random`, `std/testing`, `std/io`).
- **Bytecode Compiler, Stack VM & Tracing GC**: `--engine=vm`, `--dump-bytecode`, `.drnc` versioned serialization, `GcHeap` mark-and-sweep collector, and differential parity tests.
- **Developer Ecosystem**: Local-first package manager (`dragon.toml`, `dragon.lock`), source-level debugger (`dragon debug`), opt-in profiler (`--profile`, `--profile-json`), formatter (`dragon fmt`), linter (`dragon lint`), LSP server (`dragon lsp`), and VS Code extension (`editors/vscode/`).

## v0.1.0 (2026-12-25)
- Initial complete C++17 tree-walk interpreter, formal spec, CMake/CTest suite, ASan/UBSan CI, and M1 benchmarks (PR #3).
