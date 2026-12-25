# Dragon Performance Benchmarks (v0.2.0-rc1)

All benchmarks were executed on Apple MacBook Air M1 (`arm64`, 8 GB unified memory, `macOS-27.2.1`) using `./benchmarks/run_benchmarks.sh ./build/dragon 5 benchmarks/results.json benchmarks/results_comparison.txt` (1 warm-up + 5 measured iterations per workload, Release `-O3`).

## Tree-Walk vs Bytecode VM Comparison

| Workload | Tree-Walk (ms) | Bytecode VM (ms) | VM Speedup |
|---|---:|---:|---:|
| `startup_hello` (`examples/hello.drn`) | 3.72 | 3.91 | 0.95x |
| `loop_arithmetic_50k` (50,000 iterations) | 149.41 | 47.96 | 3.12x |
| `fib_recursive_22` (57,313 calls) | 3064.83 | 29.61 | 103.51x |
| `list_ops_5k` (5,000 push + sum) | 19.25 | 12.83 | 1.50x |
| `prime_sieve_1500` (primes up to 1,500) | 106.35 | 11.97 | 8.88x |

## Peak Process Memory (`/usr/bin/time -l` on `fib_recursive_22`)

- **Tree-Walk (`--engine=tree`)**: `2,621,440 bytes` (~2.50 MiB max RSS)
- **Bytecode VM (`--engine=vm`)**: `2,310,144 bytes` (~2.20 MiB max RSS)

*(Note: Process RSS includes the executable and C++ runtime; VM `GcHeap` allocation accounting is reported separately via `--gc-stats`.)*

## Python 3 Reference (Same Machine, Equivalent Algorithms)

- `fib_recursive_22`: `23.87 ms` (includes Python interpreter startup)
- `loop_arithmetic_50k`: `28.41 ms` (includes Python interpreter startup)

## Machine-Readable Results

Raw JSON results are committed at [benchmarks/results.json](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/results.json).
