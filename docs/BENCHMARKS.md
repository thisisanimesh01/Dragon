# Dragon Performance Benchmarks (Phase 4 M3)

All benchmarks were executed on Apple MacBook Air M1 (`arm64`, 8 GB unified memory, `macOS-27.2.1`) using `AppleClang 21.0.0.21000401` (`-DCMAKE_BUILD_TYPE=Release`). Both `v0.2.0` (`d60be1ec585390135e63e3503f39ca318b27cc5c`) and current `main` (`bc64a969689fd09b26f45276c91b2a45013c6566`) were built in isolated Release directories and measured with 1 warm-up + 10 iterations (5 iterations for tree-walk `fib_recursive_22`). Exact stdout equivalence was verified across all 5 configurations.

## End-to-End `v0.2.0` vs Current Comparison

| Workload | `v0.2.0` Tree (ms) | `v0.2.0` VM (ms) | Curr Tree (ms) | Curr VM `-O0` (ms) | Curr VM `-O1` (ms) | `VM -O1` vs `v0.2.0` VM | Peak RSS (`-O1`, KiB) |
|---|---:|---:|---:|---:|---:|---:|---:|
| `startup_hello` | 3.28 | 4.00 | 3.09 | 3.29 | 2.90 | **1.38x** | 2,336 |
| `loop_arithmetic_50k` | 150.21 | 47.76 | 157.57 | 15.23 | 13.68 | **3.49x** | 2,304 |
| `fib_recursive_22` | 3446.27 | 29.80 | 3007.34 | 9.93 | 10.10 | **2.95x** | 2,304 |
| `list_ops_5k` | 19.63 | 14.07 | 21.95 | 7.07 | 7.09 | **1.98x** | 2,848 |
| `prime_sieve_1500` | 100.33 | 10.78 | 103.03 | 4.48 | 4.34 | **2.48x** | 2,384 |
| `sort_search` | 3.70 | 3.68 | 3.50 | 3.42 | 4.75 | 0.77x *(noise)* | 2,720 |
| `closures_gc_churn` | 92.03 | 5.83 | 95.63 | 4.20 | 5.09 | **1.15x** | 2,624 |
| `module_load` | 5.20 | 4.36 | 5.58 | 3.76 | 3.97 | **1.10x** | 2,704 |
| `exception_handling` | 3.78 | 3.45 | 3.51 | 3.14 | 3.26 | **1.06x** | 2,480 |

## Memory Measurement Scope

- **Whole-Process Peak RSS** (`/usr/bin/time -l`, macOS bytes converted to KiB): **2.3–2.8 MiB** across all benchmarked workloads, including executable text, C++ runtime, operand stack, call frames, `shared_ptr` containers (`List`/`Map`/`String`/`StructInstance`), and `GcHeap`.
- **`--gc-stats` Scope**: Reports internally tracked `GcHeap` objects (`GcClosure`, `GcUpvalue`) plus VM counters (`steps`, `calls`, `peak_stack`, `max_depth`). It does **not** represent total process RSS.

## External Reference (Same Machine, Equivalent Algorithms)

- **Python 3.15.3**: `fib_recursive_22` = `23.34 ms`, `loop_arithmetic_50k` = `25.87 ms` (includes interpreter startup).
- *(Limitation: microbenchmarks compare specific hot-path kernels only and do not imply language-wide superiority.)*

## Machine-Readable Evidence

Raw JSON measurements are stored in [benchmarks/results.json](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/results.json).

## Known Limitations & Defaults

- `sort_search` (~3–5 ms) is dominated by process launch and sub-millisecond timing variance on short scripts.
- Tree-walk (`--engine=tree`) and `-O0` remain the documented defaults pending Phase 4 / `v0.3.0` release authorization.
