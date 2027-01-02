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
- Tree-walk (`--engine=tree`) and `-O0` remain the documented defaults.

---

# Phase 5 M1 Data-Processing Benchmarks

Executed on Apple MacBook Air M1 (`arm64`, 8 GB unified memory, `macOS-27.2.1`) using `Release (-O3 -DNDEBUG)` via `./benchmarks/run_data_benchmarks.sh` (2 warm-up runs, 10 measured iterations, exact stdout parity verified across `--engine=tree`, `--engine=vm -O0`, and `--engine=vm -O1` before timing).

| Workload | Tree (ms) | VM `-O0` (ms) | VM `-O1` (ms) | Peak RSS (`-O1`, KiB) | Parameters |
|---|---:|---:|---:|---:|---|
| `base64_roundtrip` | 3.22 | 3.21 | 3.25 | 2,896 | 4096 B x 5 encode/decode |
| `hex_roundtrip` | 3.22 | 4.95 | 3.32 | 2,848 | 4096 B x 5 encode/decode |
| `bytes_conversions` | 12.69 | 5.80 | 5.80 | 2,800 | 1000 int<->bytes + slice/concat |
| `csv_roundtrip` | 3.13 | 3.17 | 3.25 | 2,688 | 401 rows quoted CSV parse+stringify |
| `regex_match_replace` | 3.37 | 3.18 | 3.23 | 2,528 | 3800 B find_all + replace |
| `statistics_summary` | 6.87 | 4.54 | 4.38 | 2,832 | 2000 floats mean/median/stddev/p95 |
| `collections_pipeline` | 43.48 | 3.55 | 3.71 | 2,832 | 500 items filter/map/reduce/unique/freq/sort_by |
| `csv_to_json` | 3.94 | 3.53 | 3.68 | 3,056 | 450-row CSV->headers->stats->JSON |

Raw results are stored in [benchmarks/data_results.json](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/data_results.json) and [benchmarks/data_results.txt](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/data_results.txt).

---

# Phase 5 M2 System & Networking Benchmarks

Executed on Apple MacBook Air M1 (`arm64`, 8 GB unified memory, `macOS-27.2.1`) using `Release (-O3 -DNDEBUG)` via `./benchmarks/run_system_benchmarks.sh` (2 warm-up runs, 10 measured iterations, exact stdout parity verified across `--engine=tree`, `--engine=vm -O0`, and `--engine=vm -O1` before timing).

| Workload | Tree (ms) | VM `-O0` (ms) | VM `-O1` (ms) | Peak RSS (`-O1`, KiB) | Parameters |
|---|---:|---:|---:|---:|---|
| `tcp_loopback_throughput` | 9.77 | 9.40 | 9.24 | 6,864 | 50 x 1024 B loopback TCP send+recv |
| `http_local_latency` | 14.13 | 15.46 | 15.93 | 8,688 | 10 local loopback HTTP GET requests |
| `fs_binary_io` | 9.69 | 7.63 | 7.64 | 10,752 | 64 KiB atomic write + binary read + remove |
| `process_bounded_run` | 25.54 | 26.56 | 27.22 | 6,528 | 10 bounded `/bin/echo` spawns (no shell) |

Raw results are stored in [benchmarks/system_results.json](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/system_results.json) and [benchmarks/system_results.txt](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/system_results.txt).

---

# Phase 5 M3 Concurrency Benchmarks

Executed on Apple MacBook Air M1 (`arm64`, 8 GB unified memory, `macOS-27.2.1`) using `Release (-O3 -DNDEBUG)` via `./benchmarks/run_concurrency_benchmarks.sh` (1 warm-up, 5 measured iterations, max 4 workers, exact stdout parity verified across `--engine=tree`, `--engine=vm -O0`, and `--engine=vm -O1`).

| Workload | Tree (ms) | VM `-O0` (ms) | VM `-O1` (ms) | Peak RSS (`-O1`, KiB) | Parameters |
|---|---:|---:|---:|---:|---|
| `seq_compute_4x` | 246.53 | 31.47 | 28.14 | 7,712 | 4 x 8000-iter compute sequentially |
| `conc_compute_4x` | 67.30 | 32.82 | 23.21 | 10,960 | 4 x 8000-iter compute across 4 workers |
| `task_spawn_overhead_20` | 9.49 | 8.73 | 9.33 | 6,832 | 20 task.spawn + await_all (4-worker pool) |
| `channel_throughput_200` | 9.60 | 11.21 | 11.43 | 7,456 | 200 msgs across 2 producers + 1 consumer (cap 32) |
| `concurrent_local_http_8` | 19.18 | 25.99 | 23.81 | 10,304 | 8 concurrent local HTTP GETs across 4 workers |

Raw results are stored in [benchmarks/concurrency_results.json](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/concurrency_results.json) and [benchmarks/concurrency_results.txt](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/concurrency_results.txt).

### Worker-Count Scaling (4 x 8000-iter compute, 10 iterations, 2 warm-ups)

| Workers | Tree (ms) | VM `-O0` (ms) | VM `-O1` (ms) |
|---:|---:|---:|---:|
| `1` | 71.77 | 19.30 | 20.99 |
| `2` | 49.66 | 17.08 | 16.76 |
| `4` | 37.23 | 15.25 | 15.36 |

*(Note: Sub-linear scaling on VM reflects per-worker thread startup and isolated module-load overhead.)*

Raw scaling output: [benchmarks/concurrency_scaling.txt](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/concurrency_scaling.txt).
