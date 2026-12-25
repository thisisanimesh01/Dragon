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
| `startup_hello` (`examples/hello.drn`) | 4.85 | 4.63 | 6.64 | 0.82 |
| `loop_arithmetic_50k` (50,000 iterations) | 128.86 | 128.34 | 133.53 | 2.18 |
| `fib_recursive_22` (57,313 calls) | 2899.76 | 2867.37 | 3995.28 | 494.92 |
| `list_ops_5k` (5,000 push + sum) | 18.00 | 17.30 | 18.87 | 0.63 |
| `prime_sieve_1500` (primes up to 1,500) | 100.97 | 99.49 | 102.30 | 1.03 |

### Debug Build (`./build-debug/dragon`)

| Workload | Median (ms) | Min (ms) | Max (ms) | Stdev (ms) |
|---|---:|---:|---:|---:|
| `startup_hello` | 6.55 | 6.03 | 349.33 | 153.27 |
| `loop_arithmetic_50k` | 363.34 | 339.61 | 460.23 | 49.48 |
| `fib_recursive_22` | 3207.38 | 3152.01 | 3321.62 | 64.82 |
| `list_ops_5k` | 54.66 | 53.52 | 56.29 | 1.09 |
| `prime_sieve_1500` | 132.01 | 130.60 | 136.27 | 2.19 |

## Algorithmic Complexity & Bottleneck Analysis

- **Lexer**: O(N) single-pass over source bytes.
- **Parser**: O(T) single-pass recursive descent over token stream.
- **Tree-Walk Execution**:
  - `loop_arithmetic_50k` is **2.82x faster** in Release (`128.86 ms`) than Debug (`363.34 ms`) due to inlining and `std::variant` dispatch optimization.
  - `list_ops_5k` is **3.04x faster** in Release (`18.00 ms`) than Debug (`54.66 ms`).
  - `fib_recursive_22` (O(2^n) calls, 57,313 invocations) is dominated by per-call `std::shared_ptr<Environment>` + `std::unordered_map` allocation (~50 us/call). Moving to a bytecode VM with flat local register slots in v0.2.0 is the primary optimization path.

## Reproducing

```bash
make release
make debug
./benchmarks/run_benchmarks.sh ./build/dragon 5 benchmarks/results_release.txt
./benchmarks/run_benchmarks.sh ./build-debug/dragon 5 benchmarks/results_debug.txt
```
