# Dragon Performance Benchmarks (v0.2.0-rc1)

All benchmarks were executed on Apple MacBook Air M1 (`arm64`, 8 GB unified memory, `macOS-27.2.1`) using `./benchmarks/run_benchmarks.sh ./build/dragon 5 benchmarks/results.json benchmarks/results_comparison.txt` (1 warm-up + 5 measured iterations per workload, Release `-O3`).

## Tree-Walk vs Bytecode VM Comparison

| Workload | Tree-Walk (ms) | Bytecode VM (ms) | VM Speedup |
|---|---:|---:|---:|
| `startup_hello` (`examples/hello.drn`) | 3.74 | 3.92 | 0.95x |
| `loop_arithmetic_50k` (50,000 iterations) | 150.81 | 48.34 | 3.12x |
| `fib_recursive_22` (57,313 calls) | 3084.05 | 30.65 | 100.62x |
| `list_ops_5k` (5,000 push + sum) | 21.00 | 12.50 | 1.68x |
| `prime_sieve_1500` (primes up to 1,500) | 110.64 | 12.48 | 8.87x |

## Python 3 Reference (Same Machine, Equivalent Algorithms)

- `fib_recursive_22`: `24.83 ms` (includes Python interpreter startup)
- `loop_arithmetic_50k`: `29.33 ms` (includes Python interpreter startup)

*Note*: Dragon's Bytecode VM achieves `100.62x` speedup over the AST tree-walk interpreter on `fib_recursive_22` by replacing per-call `std::shared_ptr<Environment>` + `std::unordered_map` allocations with flat operand-stack local variable slots (`OP_GET_LOCAL`/`OP_SET_LOCAL`), constant folding, and constant-pool deduplication.

## Machine-Readable Results

Raw JSON results are committed at [benchmarks/results.json](file:///Users/animeshyadav/Desktop/project/dragon/benchmarks/results.json).
