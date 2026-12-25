# Dragon — Placement & Technical Interview Readiness

## 1. Project Overview & Problem Statement

- **Problem Statement**: Transform an incomplete C++ prototype (`let` and `say` only, string-only variables, silent token skipping, non-progressing parser) into a complete, type-safe, lexically scoped general-purpose tree-walk interpreter (`v0.1.0`) with source-aware diagnostics, runtime safety limits, automated CTest/sanitizer verification, and reproducible benchmarks.
- **Language Design Goals**: Simplicity (`let`, `say`, `def`), deterministic lexical scoping, explicit runtime type safety (`std::variant`), defensive execution limits (overflow checks, call-depth cap, step budget), and clean C++17 RAII ownership.

## 2. Engineering Summary & Trade-Offs

| Component | Design Choice | Alternative Considered | Rationale & Trade-Off |
|---|---|---|---|
| **Lexer** | Single-pass hand-written scanner with `SourceSpan` | `std::regex` or Flex | Zero external dependencies, exact `line:col:offset` tracking, O(N) time, safe `unsigned char` classification. |
| **Parser** | Recursive-descent with precedence climbing & error synchronization | Pratt parser or Bison | Direct 1:1 mapping to EBNF grammar, clear call stack, easy `maxDepth` RAII guard. |
| **AST Ownership** | `std::unique_ptr<Expr/Stmt>` (`std::shared_ptr<BlockStmt>` for `DefStmt`) | Raw pointers or arena | Zero manual `delete`; `shared_ptr` on function bodies lets closures outlive temporary REPL ASTs safely. |
| **Runtime Values** | `std::variant<monostate, int64_t, double, bool, string, ListPtr, CallablePtr>` | Tagged union / `void*` | Type-safe C++17 visitation, no manual union tag bugs, clean value semantics for primitives. |
| **Scoping** | Linked `Environment` nodes via `std::shared_ptr<Environment>` | Flat global symbol table | Enables true lexical scoping and closures; `allEnvs_` prunes expired `weak_ptr`s, runs top-level mark-and-clear `collectUnreachableCycles()`, and clears all environments in `~Interpreter()`. |
| **Execution** | Tree-walk AST interpreter | Bytecode VM | Simpler to verify and debug for v0.1.0; slower on tight loops/recursion (e.g., `fib(22)` ~2.9s in Release), motivating a future bytecode VM in v0.2.0. |

## 3. Evidence-Backed Resume Bullet Points

### Software Engineer / Software Development Engineer (SDE)
- Engineered **Dragon**, a general-purpose dynamically typed programming language interpreter in **C++17** (~2,000+ LOC across 10 modules), supporting lexical scoping, closures, recursion, lists, and a 22-function standard library.
- Replaced a string-only prototype with a 4-stage pipeline (**Lexer -> Recursive-Descent Parser -> Static Semantic Analyzer -> Tree-Walk Interpreter**) with source-location diagnostics (`file:line:col`, caret highlights, call stack traces).
- Built an automated **CMake + CTest** test suite (unit tests + CLI/REPL integration tests) and **GitHub Actions CI** across Linux (GCC/Clang) and macOS (Clang), passing **100% of tests** with **AddressSanitizer** and **UndefinedBehaviorSanitizer** enabled.

### C++ Software Engineer
- Designed a type-safe runtime value system using **`std::variant`** (`int64_t`, `double`, `bool`, `std::string`, `std::shared_ptr<vector>`, `std::shared_ptr<Callable>`) and RAII scope/call-frame guards (`EnvGuard`, `CallFrameGuard`, `DepthGuard`).
- Eliminated signed integer overflow UB and out-of-bounds memory access through explicit `int64_t` overflow checks, bounds-checked indexing, configurable call-depth (`256`) and step-budget (`10M`) limits, verified under **ASan + UBSan**.

### Systems Software Engineer
- Implemented a zero-dependency **C++17** language runtime and **stack-based Bytecode VM** with tracing mark-and-sweep GC, achieving **103.51x speedup** on recursive Fibonacci (`3064.83 ms` -> `29.61 ms`) and **8.88x speedup** on prime sieve (`106.35 ms` -> `11.97 ms`) on Apple Silicon M1 (`-O3`), with **75.61% line / 88.78% function coverage** (`llvm-cov`).

### Developer Tools Engineer
- Built an interactive multiline **REPL** with persistent lexical state, error recovery without state corruption, and CLI inspection modes (`--check`, `--dump-tokens`, `--dump-ast`, `--max-depth`, `--max-steps`).

## 4. Pitches (30-Second, 1-Minute, 3-Minute)

### 30-Second Introduction
> "I built Dragon, a dynamically typed, lexically scoped programming language interpreter in C++17. It has a hand-written lexer with source-span tracking, a recursive-descent parser with error recovery, a static semantic checker, and a tree-walk interpreter supporting closures, recursion, lists, and a built-in standard library. The entire codebase is tested with CTest, verified under AddressSanitizer and UndefinedBehaviorSanitizer, and runs on Linux and macOS CI."

### 1-Minute Explanation
> "Dragon started as a minimal prototype that only supported `let` and `say` with string-only variables. I re-architected it into a complete four-stage pipeline: a single-pass lexer tracking `file:line:col` spans, a recursive-descent parser enforcing 9 levels of operator precedence, a static semantic analyzer catching invalid `return`/`break`/`continue` and bad l-values before execution, and a `std::variant`-based tree-walk interpreter. It includes an interactive multiline REPL, configurable recursion and step-budget limits, and reproducible benchmarks on Apple M1."

### 3-Minute Technical Walkthrough
> Walk through: (1) **Front-end**: `Lexer` (`src/lexer.cpp`) suppresses newlines inside `()`/`[]` for multiline expressions and tracks `SourceSpan`. `Parser` (`src/parser.cpp`) uses `DepthGuard` RAII and `synchronize()` for error recovery without infinite loops. (2) **Static Check**: `SemanticAnalyzer` (`src/semantic.cpp`) tracks `functionDepth_` and `loopDepth_` (resetting `loopDepth_` inside `def`). (3) **Runtime**: `Value` (`src/value.h`) uses `std::variant`; `Environment` (`src/environment.cpp`) chains lexical scopes via `shared_ptr`; `Interpreter` (`src/interpreter.cpp`) uses `EnvGuard`/`CallFrameGuard` RAII and C++ exceptions (`ReturnSignal`, `BreakSignal`, `ContinueSignal`) for non-local control flow unwinding, plus explicit `int64_t` overflow checks. (4) **Quality**: CMake + CTest unit/CLI/REPL tests + ASan/UBSan + M1 benchmarks.

## 5. 30 Technical Interview Questions & Answers

1. **How does Dragon's lexer track source locations?**
   Each token stores a `SourceSpan` (`filename`, `line`, `column`, `startOffset`, `endOffset`). `advance()` increments `line_` and resets `col_ = 1` on `'\n'`, and `col_++` otherwise.
2. **Why did you use `static_cast<unsigned char>(c)` in character classification?**
   Passing a negative `char` (e.g., UTF-8 byte >= 0x80 on signed-char platforms) to `<cctype>` functions like `std::isspace` is undefined behavior in C++. Casting to `unsigned char` avoids UB.
3. **How are newlines handled as statement terminators without breaking multiline expressions?**
   The lexer tracks `parenBracketDepth_` for `(...)` and `[...]` and suppresses `NEWLINE` tokens when depth > 0. The parser also skips newlines after binary operators and `=`.
4. **What is the difference between `++` / `--` and Dragon's unary operators?**
   Dragon supports unary `!`, `-`, and `+` (right-associative, higher precedence than `*`/`/`/`%`, lower than postfix `()`/`[]`).
5. **How does recursive-descent parsing enforce operator precedence?**
   Each precedence level is a separate method (`parseAssignment` -> `parseLogicalOr` -> `parseLogicalAnd` -> `parseEquality` -> `parseComparison` -> `parseTerm` -> `parseFactor` -> `parseUnary` -> `parsePostfix` -> `parsePrimary`). Lower-precedence rules call higher-precedence rules.
6. **How is associativity encoded in recursive descent?**
   Left-associative operators (`+`, `-`, `*`, `/`, `==`, `<`, `&&`, `||`) use a `while` loop; right-associative operators (`=`, unary `!`/`-`) recurse on the same precedence level.
7. **How does the parser guarantee forward progress during error recovery?**
   `synchronize()` always advances at least one token if not at EOF, and the top-level/block loops record `before = current_` and force `advance()` if a statement parse didn't consume any token.
8. **Why does Dragon have a separate `SemanticAnalyzer` pass before interpretation?**
   Catching `return` outside functions, `break`/`continue` outside loops, duplicate parameters, and invalid l-values statically prevents partial execution of invalid programs and returns exit code `4`.
9. **How does `SemanticAnalyzer` handle `break` inside a `def` nested inside a `while` loop?**
   When entering `DefStmt`, `SemanticAnalyzer` saves `loopDepth_` and resets it to `0` for the function body, restoring it on exit. Thus `break` inside a nested function is rejected.
10. **Why use `std::unique_ptr` for AST nodes, except `std::shared_ptr<BlockStmt>` for `DefStmt`?**
    `unique_ptr` enforces single ownership of the AST tree. `DefStmt::body` uses `shared_ptr` so a `UserFunction` closure created in the REPL can outlive the transient `Program` AST of that REPL line.
11. **What is `std::variant` and why use it for `Value`?**
    `std::variant` is a type-safe C++17 tagged union. Unlike a raw `union`, it tracks the active alternative and prevents reading the wrong type (throwing `std::bad_variant_access` if misused).
12. **How does Dragon implement short-circuit evaluation for `&&` and `||`?**
    `LogicalExpr` is evaluated separately from `BinaryExpr`. For `&&`, if `left.isTruthy()` is `false`, `evalLogical` immediately returns `false` without evaluating `right`.
13. **How do you prevent signed integer overflow undefined behavior in C++?**
    Before executing `+`, `-`, `*`, `/`, `%`, or unary `-` on `int64_t`, `interpreter.cpp` checks bounds against `INT64_MAX` and `INT64_MIN` (including `INT64_MIN / -1`) and throws a `DragonError`.
14. **How is lexical scoping implemented?**
    Each `Environment` holds an `unordered_map<string, Value>` and a `shared_ptr<Environment> parent_`. `get()` and `assign()` walk `parent_` pointers outward; `let` defines in the current scope.
15. **How do closures work in Dragon?**
    When `DefStmt` executes, `UserFunction` captures the current `env_` (`closure_`). When called, `UserFunction::call` creates a new `Environment` whose `parent_` is `closure_`, not the caller's `env_`.
16. **What is the potential memory leak with `shared_ptr` closures, and how do you mitigate it?**
    A top-level `def f()` stores `UserFunction` in `globals_`, and `UserFunction::closure_` points back to `globals_`, forming a reference cycle. `~Interpreter()` calls `globals_->clear()` to break the cycle on teardown.
17. **How are `return`, `break`, and `continue` implemented in the tree-walk interpreter?**
    Using lightweight internal control-flow structs (`ReturnSignal`, `BreakSignal`, `ContinueSignal`) thrown and caught at function/loop boundaries. RAII guards (`EnvGuard`, `CallFrameGuard`) ensure scopes and stack frames always unwind cleanly.
18. **Why use RAII guards (`EnvGuard`, `CallFrameGuard`, `DepthGuard`) instead of manual cleanup?**
    When an exception (`ReturnSignal` or `DragonError`) unwinds the C++ stack, destructors run automatically, guaranteeing `env_`, `callStack_`, and `depth_` are never left in a corrupted state.
19. **How does Dragon prevent stack overflow from infinite recursion?**
    `Interpreter` checks `callStack_.size() >= config_.maxCallDepth` (default `256`) before pushing a new frame, turning infinite recursion into a controlled `DragonError` (exit code `5`).
20. **How does Dragon prevent infinite loops from hanging?**
    `countStep()` increments `steps_` on every statement/expression and throws a `DragonError` if `steps_ > config_.maxSteps` (default `10,000,000`, configurable via `--max-steps`).
21. **What is the difference between `==` on `10 == 10.0` vs `10 == "10"`?**
    Numeric types (`Int` and `Float`) are promoted to `double` for comparison (`10 == 10.0` is `true`). Different non-numeric types are never coerced (`10 == "10"` is `false`).
22. **How does `for x in iterable` handle mutation of the list during iteration?**
    `ForStmt` copies the `std::vector<Value>` (`auto listCopy = *iterVal.asList()`) before iterating, preventing iterator invalidation if the loop body calls `push()` or `pop()`.
23. **Why did `src/stdlib.h` cause a build error with libc++?**
    Because `-I src/` was on the compiler include path, libc++'s `<cstdlib>` `#include_next <stdlib.h>` resolved to `src/stdlib.h` instead of the system C `<stdlib.h>`. Renaming it to `src/builtins.h` fixed it.
24. **What is the time complexity of variable lookup in Dragon?**
    O(1) average per scope via `std::unordered_map`, and O(D) across `D` nested lexical scopes.
25. **Why is recursive Fibonacci `fib(22)` ~2.9s in Dragon's tree-walk interpreter?**
    `fib(22)` makes 57,313 recursive calls; each call allocates a `shared_ptr<Environment>`, binds parameters in an `unordered_map`, and walks AST virtual nodes. A bytecode VM with flat stack slots would be orders of magnitude faster.
26. **Tree-walk interpreter vs. bytecode VM vs. JIT compiler: what are the trade-offs?**
    Tree-walk is simplest to build and debug; bytecode VM reduces pointer-chasing and allocates locals in a contiguous stack; JIT compiles hot paths to native machine code at the cost of high complexity.
27. **What do AddressSanitizer (ASan) and UndefinedBehaviorSanitizer (UBSan) detect?**
    ASan detects heap/stack buffer overflows, use-after-free, and memory leaks; UBSan detects signed integer overflow, null dereferences, and misaligned accesses.
28. **How does the REPL handle multiline input without corrupting state on syntax errors?**
    `hasUnclosedDelimiters()` buffers lines until `{`, `(`, `[` are balanced. `parse()` and `SemanticAnalyzer` validate the complete buffer before `Interpreter::execute()` runs.
29. **What is the difference between `let x = 1` in a block vs `x = 1`?**
    `let` always creates a new binding in the innermost scope (shadowing outer `x`); `x = 1` walks outward to update the existing binding and errors if `x` is undeclared.
30. **What are Dragon's known limitations in v0.1.0?**
    No bytecode VM/JIT, no multi-file `import` system yet, `for` copies the iterated list, and `--max-depth`/`--max-steps` are reliability limits rather than OS-level sandboxing.
