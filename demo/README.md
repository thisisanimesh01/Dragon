# Dragon Demonstrations

This directory contains executable Dragon demonstration programs (`.drn`) and their actual recorded execution outputs (`.txt`) across both the tree-walk reference interpreter (`--engine=tree`) and the stack-based bytecode VM (`--engine=vm`).

## Structure

```text
demo/
├── README.md
├── run.sh
├── test_cases/   # Executable Dragon demonstration programs (.drn)
└── results/      # Recorded execution outputs and exit codes (.txt)
```

## Running Demonstrations

From the repository root (`dragon/`), build Dragon if needed and run `./demo/run.sh`:

```bash
make release
./demo/run.sh
```

To use a custom Dragon binary path:

```bash
DRAGON_BIN=./build-debug/dragon ./demo/run.sh
```

`run.sh` executes every `.drn` file in `demo/test_cases/` with both `--engine=tree` and `--engine=vm`, records stdout/stderr and exit codes verbatim into the matching `demo/results/<name>.txt` file, and reports engine parity.

## Demonstrations

| Test Case | Result File | Description |
|---|---|---|
| [`test_cases/01_basics_control_flow.drn`](test_cases/01_basics_control_flow.drn) | [`results/01_basics_control_flow.txt`](results/01_basics_control_flow.txt) | Variables (`let`, `const`), string interpolation, `for`/`continue` loops, default parameters, and variadic functions. |
| [`test_cases/02_closures_and_structs.drn`](test_cases/02_closures_and_structs.drn) | [`results/02_closures_and_structs.txt`](results/02_closures_and_structs.txt) | Lexical closures, lambdas (`fn`), `struct` definitions with `this` methods, and `std/collections` filtering. |
| [`test_cases/03_stdlib_modules.drn`](test_cases/03_stdlib_modules.drn) | [`results/03_stdlib_modules.txt`](results/03_stdlib_modules.txt) | Standard library showcase covering `std/math`, `std/strings`, `std/collections`, `std/json`, `std/path`, and `std/random`. |
| [`test_cases/04_error_handling.drn`](test_cases/04_error_handling.drn) | [`results/04_error_handling.txt`](results/04_error_handling.txt) | Structured exception handling with `try`, `catch`, `finally`, and `throw`. |
| [`test_cases/05_runtime_error_diagnostic.drn`](test_cases/05_runtime_error_diagnostic.drn) | [`results/05_runtime_error_diagnostic.txt`](results/05_runtime_error_diagnostic.txt) | Intentional uncaught runtime error (division by zero) demonstrating error diagnostics and expected exit code `5`. |
| [`test_cases/06_runtime_stabilization.drn`](test_cases/06_runtime_stabilization.drn) | [`results/06_runtime_stabilization.txt`](results/06_runtime_stabilization.txt) | Runtime stabilization checks: logical `&&`/`\|\|` bool normalization and re-entrant `std/collections` exception unwinding. |
| [`test_cases/07_module_system.drn`](test_cases/07_module_system.drn) | [`results/07_module_system.txt`](results/07_module_system.txt) | VM-native local module execution, nested imports, module-local state isolation, cross-module default parameters, and closures (using supporting modules in `test_cases/fixtures/`). |
| [`test_cases/08_numeric_boundaries.drn`](test_cases/08_numeric_boundaries.drn) | [`results/08_numeric_boundaries.txt`](results/08_numeric_boundaries.txt) | Exact `int64_t`/`float` comparison, `NaN` ordering, `int64` overflow catching, `floor`/`ceil`/`abs`. |
| [`test_cases/09_gc_and_container_stress.drn`](test_cases/09_gc_and_container_stress.drn) | [`results/09_gc_and_container_stress.txt`](results/09_gc_and_container_stress.txt) | Allocation-heavy closure/container stress and cyclic container rejection. |
| [`test_cases/10_stdlib_validation.drn`](test_cases/10_stdlib_validation.drn) | [`results/10_stdlib_validation.txt`](results/10_stdlib_validation.txt) | Standard library validation across `std/math`, `std/strings`, `std/collections`, `std/json`, `std/path`, `std/random`, `std/testing`, and `std/io`. |
| [`test_cases/11_constant_folding.drn`](test_cases/11_constant_folding.drn) | [`results/11_constant_folding.txt`](results/11_constant_folding.txt) | Pure literal constant folding (`-O1`) with overflow and division-by-zero runtime error preservation. |
| [`test_cases/12_control_flow_optimization.drn`](test_cases/12_control_flow_optimization.drn) | [`results/12_control_flow_optimization.txt`](results/12_control_flow_optimization.txt) | Conservative `const` propagation, constant-condition simplification, and dead-code elimination. |
| [`test_cases/13_optimization_semantic_parity.drn`](test_cases/13_optimization_semantic_parity.drn) | [`results/13_optimization_semantic_parity.txt`](results/13_optimization_semantic_parity.txt) | 3-way semantic parity (`tree`, `vm -O0`, `vm -O1`) across peephole, boolean normalization, signed zero, mutables, and `try/catch/finally`. |
| [`test_cases/14_vm_execution_stress.drn`](test_cases/14_vm_execution_stress.drn) | [`results/14_vm_execution_stress.txt`](results/14_vm_execution_stress.txt) | Bounded integer fast-path arithmetic and loop dispatch stress. |
| [`test_cases/15_function_call_stress.drn`](test_cases/15_function_call_stress.drn) | [`results/15_function_call_stress.txt`](results/15_function_call_stress.txt) | Deep recursion (`sum_rec(100)`) and call-frame stress (`fib(18)`). |
| [`test_cases/16_memory_gc_stress.drn`](test_cases/16_memory_gc_stress.drn) | [`results/16_memory_gc_stress.txt`](results/16_memory_gc_stress.txt) | Closure and container allocation churn under tracing GC. |
| [`test_cases/17_mixed_type_fast_paths.drn`](test_cases/17_mixed_type_fast_paths.drn) | [`results/17_mixed_type_fast_paths.txt`](results/17_mixed_type_fast_paths.txt) | Mixed-type fallback paths for VM integer fast paths (`float`, `string`, `list`, `NaN`, signed zero, runtime errors). |
| [`test_cases/18_performance_workloads.drn`](test_cases/18_performance_workloads.drn) | [`results/18_performance_workloads.txt`](results/18_performance_workloads.txt) | Representative bounded loop, recursion, and list workloads. |
| [`test_cases/19_memory_lifetime_validation.drn`](test_cases/19_memory_lifetime_validation.drn) | [`results/19_memory_lifetime_validation.txt`](results/19_memory_lifetime_validation.txt) | Closure capture lifetime, default parameter args, and mutable container isolation. |
| [`test_cases/20_bytes_and_encoding.drn`](test_cases/20_bytes_and_encoding.drn) | [`results/20_bytes_and_encoding.txt`](results/20_bytes_and_encoding.txt) | Binary data manipulation (`std/bytes`) and Base64, hexadecimal, and URL percent encoding (`std/encoding`). |
| [`test_cases/21_csv_processing.drn`](test_cases/21_csv_processing.drn) | [`results/21_csv_processing.txt`](results/21_csv_processing.txt) | RFC 4180 CSV parsing with quoted/multiline fields, header mapping, and serialization (`std/csv`). |
| [`test_cases/22_regex_operations.drn`](test_cases/22_regex_operations.drn) | [`results/22_regex_operations.txt`](results/22_regex_operations.txt) | Bounded linear-time Thompson NFA regex matching, searching, replacement, and splitting (`std/regex`). |
| [`test_cases/23_statistics.drn`](test_cases/23_statistics.drn) | [`results/23_statistics.txt`](results/23_statistics.txt) | Descriptive statistics, Welford variance/standard deviation, and linear-interpolation percentiles (`std/statistics`). |
| [`test_cases/24_data_processing_pipeline.drn`](test_cases/24_data_processing_pipeline.drn) | [`results/24_data_processing_pipeline.txt`](results/24_data_processing_pipeline.txt) | End-to-end data processing pipeline combining `std/csv`, `std/statistics`, `std/collections`, `std/strings`, and `std/json`. |

## Maintenance Rules

- Keep `demo/` separate from the formal automated test suite in `tests/`.
- Never create phase-specific or milestone-specific subdirectories inside `demo/`.
- Re-run `./demo/run.sh` after every milestone or completed phase and commit updated `.drn` and `.txt` files together.
- `25_tcp_networking.drn` – Bounded loopback TCP listener/client (`std/net` with `--allow-net-host 127.0.0.1`)
- `26_http_client.drn` – Local HTTP fixture GET/POST client (`std/http` with `--allow-http-host 127.0.0.1`)
- `27_filesystem_operations.drn` – Binary I/O, atomic writes, stat, copy, and cleanup (`std/fs`, `std/path`)
- `28_system_information.drn` – OS, architecture, CPU count, and monotonic timing (`std/system`)
- `29_process_execution.drn` – Non-shell child execution (`std/process` with `--allow-exec /bin/echo`)
- `30_api_data_processing.drn` – Local HTTP CSV fetch → statistics → atomic JSON export
- `31_task_execution.drn` – Structured task spawn, await, and status (`std/task`)
- `32_parallel_computation.drn` – Parallel bounded computation & deep-copy mutation isolation
- `33_channel_message_passing.drn` – Bounded FIFO channel producer-consumer (`std/channel`)
- `34_task_cancellation.drn` – Cooperative task cancellation & status inspection
- `35_concurrent_api_processing.drn` – Concurrent local HTTP fetches → CSV → statistics
- `36_data_analysis_application.drn` – CSV analysis → statistics → atomic JSON report
- `37_local_api_client.drn` – Authorized local HTTP client with JSON summary
- `38_parallel_data_pipeline.drn` – Parallel task pipeline with bounded channel aggregation
- `39_filesystem_automation.drn` – Atomic file transformation and cleanup
- `40_system_and_security_validation.drn` – System info, denied env check, and authorized process execution
- `41_language_server_symbols.drn` – Struct/function/variable symbols & LSP symbol/hover/definition verification (`results/41_language_server_symbols_lsp.json`)
- `42_module_navigation.drn` – Cross-file module import & export navigation via `dragon lsp` (`results/42_module_navigation_lsp.json`)
- `43_standard_library_intelligence.drn` – Standard-library module intelligence (`std/math`, `std/strings`, `std/json`) via `dragon lsp` (`results/43_standard_library_intelligence_lsp.json`)
- `44_editor_navigation.drn` – Struct/function navigation & LSP symbol/hover/definition verification (`results/44_editor_navigation_lsp.json`)
- `45_editor_development_workflow.drn` – End-to-end editor workflow with `std/math` and `std/json` (`results/45_editor_development_workflow_lsp.json`)
- Never fabricate results or conceal failing demonstrations; record actual outputs and exit codes.
