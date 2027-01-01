# Dragon Architecture

## 1. Compilation Front-End and Interpreter Pipeline

```mermaid
flowchart LR
    Src["Source File (.drn)"] --> Lexer["Lexer (src/lexer.cpp)"]
    Lexer -->|"Token Stream + SourceSpan"| Parser["Recursive-Descent Parser (src/parser.cpp)"]
    Parser -->|"AST (Program / Stmt / Expr)"| Semantic["Semantic Analyzer (src/semantic.cpp)"]
    Semantic -->|"Validated AST"| Interp["Tree-Walk Interpreter (src/interpreter.cpp)"]
    Interp -->|"Output"| Stdout["stdout"]
    Lexer -.->|"Lexical Error (exit 2)"| Diag["Diagnostic Formatter (src/diagnostic.cpp)"]
    Parser -.->|"Syntax Error (exit 3)"| Diag
    Semantic -.->|"Semantic Error (exit 4)"| Diag
    Interp -.->|"Runtime Error (exit 5)"| Diag
    Diag --> Stderr["stderr"]
```

## 2. AST Structure

```mermaid
classDiagram
    class Expr {
        +SourceSpan span
    }
    class Stmt {
        +SourceSpan span
    }
    Expr <|-- LiteralExpr
    Expr <|-- IdentifierExpr
    Expr <|-- UnaryExpr
    Expr <|-- BinaryExpr
    Expr <|-- LogicalExpr
    Expr <|-- GroupingExpr
    Expr <|-- AssignExpr
    Expr <|-- CallExpr
    Expr <|-- ListExpr
    Expr <|-- IndexExpr

    Stmt <|-- LetStmt
    Stmt <|-- SayStmt
    Stmt <|-- ExprStmt
    Stmt <|-- BlockStmt
    Stmt <|-- IfStmt
    Stmt <|-- WhileStmt
    Stmt <|-- ForStmt
    Stmt <|-- DefStmt
    Stmt <|-- ReturnStmt
    Stmt <|-- BreakStmt
    Stmt <|-- ContinueStmt
```

## 3. Runtime Value Representation

```mermaid
flowchart TD
    Value["Value (std::variant)"]
    Value --> Null["std::monostate (null)"]
    Value --> Int["int64_t (int)"]
    Value --> Float["double (float)"]
    Value --> Bool["bool (bool)"]
    Value --> Str["std::string (string)"]
    Value --> List["std::shared_ptr&lt;std::vector&lt;Value&gt;&gt; (list)"]
    Value --> Fn["std::shared_ptr&lt;Callable&gt; (function)"]
    Fn --> UserFn["UserFunction (AST body + closure)"]
    Fn --> BuiltinFn["BuiltinFunction (C++ lambda)"]
```

## 4. Environment and Scope Resolution

```mermaid
flowchart BT
    Inner["Loop / Block Environment"] -->|"parent_"| FnEnv["Function Call Environment (params + locals)"]
    FnEnv -->|"parent_ (closure_)"| Outer["Enclosing Scope Environment"]
    Outer -->|"parent_"| Global["Global Environment (stdlib + top-level defs)"]
```

## 5. Function Invocation and Call Stack

```mermaid
flowchart LR
    AST["Validated AST"] --> Compiler["BytecodeCompiler (src/compiler.cpp)"]
    Compiler -->|"BytecodeModule (.drnc)"| VM["DragonVM (src/vm.cpp)"]
    VM <-->|"Operand Stack & Call Frames"| Stack["Value Stack"]
    VM -->|"Allocate / Trace Roots"| GC["GcHeap Mark-and-Sweep (src/gc.cpp)"]
    VM -->|"Stdlib & Modules"| Mod["ModuleLoader & Stdlib"]
```


```mermaid
sequenceDiagram
    participant Caller as Interpreter::evalCall
    participant Fn as UserFunction::call
    participant Stack as callStack_
    participant Env as fnEnv (Environment)
    participant Body as BlockStmt

    Caller->>Fn: call(interpreter, args, callSpan)
    Fn->>Fn: Check callStack_.size() < maxCallDepth
    Fn->>Stack: Push frame (CallFrameGuard RAII)
    Fn->>Env: Create child env (parent = closure_)
    Fn->>Env: Bind parameters
    Fn->>Body: executeBlock(body, fnEnv)
    alt ReturnStmt executed
        Body-->>Fn: throws ReturnSignal(value)
    else End of block
        Body-->>Fn: normal return (null)
    end
    Fn->>Stack: Pop frame (~CallFrameGuard)
    Fn-->>Caller: Return Value
```

## 6. VM-Native Module Execution and Ownership

When running with `--engine=vm`, `OP_IMPORT` routes `std/*` imports through the native stdlib loader and compiles local `.drn` modules to verified `BytecodeModule`s executed directly on `DragonVM`:

- **Explicit Module Ownership**: Each `GcClosure` stores a stable `const BytecodeModule*` (`module`) and `std::shared_ptr<Environment>` (`moduleEnv`), eliminating any dependency on `loadedModules_.back()`. Default-parameter thunks, nested `OP_CLOSURE`s, and `OP_STRUCT` methods inherit their parent's `module` and `moduleEnv`.
- **Module-Local Globals**: Each imported `.drn` module executes in its own `Environment` chained to the shared builtins root, preventing top-level global collisions across modules while keeping `vmModuleEnvs_` rooted for `GcHeap` mark-and-sweep collection.
- **Caching & Failure Recovery**: `DragonVM::loadVmModule` reuses `ModuleLoader::resolvePath` for canonical path containment (`--sandbox-root`) and search paths, detects circular imports via `vmLoadingStack_`, and commits to `vmModuleCache_` only after module initialization succeeds. Failed imports roll back transient module/environment state cleanly.
- **Native Stdlib Partitioning**: Native standard library modules are registered across `src/stdlib_modules.cpp` (core, math, strings, collections, json, path, fs, datetime, random, testing, io) and `src/stdlib_data.cpp` (`std/bytes`, `std/encoding`, `std/csv`, `std/regex`, `std/statistics`) via `populateDataStdlibModule()`.

## 7. Bytecode Optimization Pipeline (`-O0` / `-O1`)

Implemented in `src/optimizer.h`, `src/optimizer.cpp`, and `src/compiler.cpp`:

- **`-O0` (default)**: Reference unoptimized bytecode (all optimization passes disabled, still verified by `verifyBytecodeModule`).
- **`-O1` (opt-in safe baseline)**:
  - **Front-End Passes**: Pure literal constant folding (overflow-checked `int64_t`, `string`, `bool`, unary `-`/`+`/`!`; never folds division by zero, `INT64_MIN` negation/division, or unsafe floats), conservative constant propagation for proven immutable literal `const` locals, and constant-condition control-flow simplification (`if true/false`, `while false`).
  - **Post-Compile Passes (`optimizeBytecodeModule`)**: Dead-code elimination after unconditional terminators, safe peephole & redundant stack-op elimination (`push; OP_POP`, `OP_TRUE/FALSE; OP_NOT`, redundant `OP_NOT; OP_NOT` on boolean producers), forward jump threading & zero-offset jump removal, and bitwise-exact constant-pool deduplication & compaction (preserving `-0.0 != +0.0` and `NaN`).
  - **Integrity Guarantee**: All jump offsets, `OP_LOOP` offsets, `OP_PUSH_TRY` handler IPs, source spans, and constant indices are remapped, followed by mandatory `verifyBytecodeModule`. Optional `--opt-stats` writes instruction/constant counts and timing to `stderr`.

## 8. VM Execution & Memory Optimizations (Phase 4 M2)

- **Zero-Copy Span Lookup**: `DragonVM::runLoop` binds `const SourceSpan& span` directly into the stable `shared_ptr<const BytecodeModule>` chunk instead of copying `SourceSpan` (`std::string filename`) on every dispatched instruction.
- **In-Place Integer Fast Paths**: `OP_ADD`, `OP_SUB`, `OP_MUL`, `OP_DIV`, `OP_MOD`, `OP_EQ`, `OP_NEQ`, `OP_LT`, `OP_LE`, `OP_GT`, `OP_GE`, and `OP_NEG` mutate the operand stack in place for `int64_t` operands with full overflow and division-by-zero checks, falling back to `applyBinOp` for non-integer operands.
- **Pre-Reserved Stack & Frame Buffers**: `DragonVM` pre-reserves `stack_` (256 slots) and `frames_` (64 frames) to eliminate early vector reallocations.
- **Opt-In Runtime & GC Instrumentation**: `GcStats` tracks `totalAllocations` and `peakBytesAllocated`, and `DragonVM` tracks `callsExecuted()`, `stepsExecuted()`, `peakStackSize()`, and `maxCallDepthSeen()`, reported via `--gc-stats` on `stderr` without affecting `stdout`.
