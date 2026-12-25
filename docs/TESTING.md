# Testing Dragon

## Test Suites

1. **C++ Unit Tests (`tests/unit_tests.cpp`)**:
   - **Lexer**: valid tokens, spans, comments, escape sequences, malformed literals, unrecognized characters.
   - **Parser**: operator precedence, associativity, error recovery, progress guarantees, nesting depth limits.
   - **Runtime & Types**: `int`, `float`, `bool`, `string` (including empty string `""`), `null`, `list`, short-circuit `&&`/`||`, integer overflow protection, division/modulo by zero.
   - **Scopes & Control Flow**: lexical scoping, shadowing, `if`/`else if`/`else`, `while`, `for`, `break`, `continue`.
   - **Functions & Recursion**: `def`, parameters, closures, arity checks, recursion depth limits, execution step budgets.
   - **Semantic Analysis**: `return` outside function, `break`/`continue` outside loop, invalid assignment targets, duplicate parameters.
   - **Diagnostics & AST**: `dumpAst()` and `formatDiagnostic()` formatting.

2. **CLI & REPL Integration Tests (`tests/cli_tests.sh`)**:
   - `--version`, `--help`, `--check`, `--dump-tokens`, `--dump-ast`
   - `examples/hello.drn` compatibility
   - Exit codes `2`, `3`, `4`, `5`
   - REPL persistent variables/functions, multiline `{ ... }`, error recovery, `:quit`

## Running Tests

```bash
# Release build + CTest
make test

# Debug build with AddressSanitizer + UndefinedBehaviorSanitizer
make sanitizers
```
