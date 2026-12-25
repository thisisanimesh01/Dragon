# Dragon Performance Benchmarks

All benchmarks were executed on the target development machine using `benchmarks/run_benchmarks.sh` (5 iterations per workload).

## Environment

- **Hardware**: Apple MacBook Air M1 (arm64, 8 GB unified memory)
- **OS**: macOS (`macOS-27.2.1-arm64-arm-64bit-Mach-O`)
- **Compiler**: Apple Clang 21.0.0 (`clang-2100.4.1.1`)
- **Build Modes**:
  - Release (`-DCMAKE_BUILD_TYPE=Release`, `-O3 -DNDEBUG`)
  - Debug (`-DCMAKE_BUILD_TYPE=Debug`, `-g`)

## Results

### Release Build (`./build/dragon`)

| Workload | Median (ms) | Min (ms) | Max (ms) | Stdev (ms) |
|---|---:|---:|---:|---:|
| `startup_hello` (`examples/hello.drn`) | 5.84 | 4.03 | 15.44 | 4.51 |
| `loop_arithmetic_50k` (50,000 iterations) | 164.73 | 133.96 | 296.09 | 63.50 |
| `fib_recursive_22` (57,313 calls) | 4156.76 | 3032.05 | 10156.76 | 2868.26 |
| `list_ops_5k` (5,000 push + sum) | 18.92 | 18.02 | 19.58 | 0.56 |
| `prime_sieve_1500` (primes up to 1,500) | 102.94 | 101.38 | 111.72 | 4.14 |

### Debug Build (`./build-debug/dragon`)

| Workload | Median (ms) | Min (ms) | Max (ms) | Stdev (ms) |
|---|---:|---:|---:|---:|
| `startup_hello` | 4.52 | 4.32 | 9.99 | 2.50 |
| `loop_arithmetic_50k` | 374.03 | 364.44 | 398.60 | 14.35 |
| `fib_recursive_22` | 3582.08 | 3298.49 | 4770.68 | 606.89 |
| `list_ops_5k` | 77.33 | 61.06 | 168.55 | 43.66 |
| `prime_sieve_1500` | 164.85 | 146.62 | 205.11 | 22.62 |

## Algorithmic Complexity & Bottleneck Analysis

- **Lexer**: O(N) single-pass over source bytes.
- **Parser**: O(T) single-pass recursive descent over token stream.
- **Tree-Walk Execution**:
  - `loop_arithmetic_50k` is **2.27x faster** in Release (`164.73 ms`) than Debug (`374.03 ms`) due to inlining and `std::variant` dispatch optimization.
  - `list_ops_5k` is **4.09x faster** in Release (`18.92 ms`) than Debug (`77.33 ms`).
  - `fib_recursive_22` (O(2^n) calls, 57,313 invocations) is dominated by per-call `std::shared_ptr<Environment>` + `std::unordered_map` allocation. Moving to a bytecode VM with flat local register slots in v0.2.0 is the primary optimization path.

## Reproducing

```bash
make release
make debug
./benchmarks/run_benchmarks.sh ./build/dragon 5 benchmarks/results_release.txt
./benchmarks/run_benchmarks.sh ./build-debug/dragon 5 benchmarks/results_debug.txt
```
