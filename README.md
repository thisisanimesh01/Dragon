# Dragon Programming Language

Dragon (`.drn`) is a dynamically typed, lexically scoped, general-purpose interpreted programming language implemented in C++17.

## Current Version and Status

- **Version**: `v0.1.0` (Release Candidate)
- **Implementation**: Tree-walk interpreter in C++17
- **Status**: Feature-complete for `v0.1.0` (lexer, recursive-descent parser, AST, static semantic analyzer, typed runtime, lexical scopes, closures, control flow, lists, standard library, interactive REPL, configurable safety limits, CTest suite, ASan/UBSan clean, and CI).

## Language Capabilities

- **Variables & Lexical Scoping**: `let` declarations, block scoping, shadowing, closures.
- **Dynamic Runtime Types**: `int` (`int64_t`), `float` (`double`), `bool`, `string`, `null`, `list`, `function`.
- **Expressions & Precedence**: Arithmetic (`+`, `-`, `*`, `/`, `%`), comparisons (`<`, `<=`, `>`, `>=`, `==`, `!=`), short-circuiting logic (`&&`, `||`, `!`), unary operators, list indexing.
- **Control Flow**: `if` / `else if` / `else`, `while`, `for ... in ...`, `break`, `continue`.
- **Functions & Recursion**: First-class `def` functions, lexical closures, recursion with call-depth protection.
- **Standard Library**: `len`, `type`, `str`, `int`, `float`, `bool`, `abs`, `min`, `max`, `sqrt`, `pow`, `floor`, `ceil`, `push`, `pop`, `slice`, `range`, `input`, `upper`, `lower`, `trim`, `split`, `join`.
- **Diagnostics & REPL**: Source-aware error formatting (`file:line:col` + caret + call stack) and multiline interactive REPL.

## Example Program

```dragon
def factorial(n) {
    if n <= 1 {
        return 1
    }
    return n * factorial(n - 1)
}

let nums = [1, 2, 3, 4, 5]
for n in nums {
    say "factorial(" + str(n) + ") = " + str(factorial(n))
}
```

## Architecture

Dragon follows a classic 4-stage front-end and tree-walk execution pipeline:

```
Source (.drn) -> Lexer -> Parser -> AST -> SemanticAnalyzer -> Tree-Walk Interpreter
```

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for detailed Mermaid diagrams of the pipeline, AST, runtime values, lexical environments, and call stack.

## Quick Start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/dragon examples/hello.drn
```

Or using the Makefile wrapper:

```bash
make
./build/dragon examples/hello.drn
```

## Installation and Compilation

- **Requirements**: C++17 compiler (`clang++` or `g++`), CMake >= 3.16, Make (optional).
- **Release build**: `make release` (artifacts in `build/`)
- **Debug build**: `make debug` (artifacts in `build-debug/`)
- **Sanitizers (ASan + UBSan)**: `make sanitizers` (artifacts in `build-asan/`)
- **Clean**: `make clean`

## CLI Reference

```bash
dragon                         # Start interactive REPL
dragon --repl                  # Start interactive REPL
dragon examples/hello.drn      # Execute a Dragon script
dragon --check file.drn        # Lex, parse, and validate semantics without running
dragon --dump-tokens file.drn  # Print token stream
dragon --dump-ast file.drn     # Print AST structure
dragon --max-depth 512 f.drn   # Configure max parser/call depth (default: 256)
dragon --max-steps 100000 f.drn # Configure execution step budget (default: 10000000)
dragon --version               # Print version
dragon --help                  # Print usage
```

See [docs/CLI_REFERENCE.md](docs/CLI_REFERENCE.md) for full details and exit codes.

## Language Syntax

See [docs/LANGUAGE_SPEC.md](docs/LANGUAGE_SPEC.md) for the formal EBNF grammar, operator precedence table, and statement termination rules.

## Runtime Types

| Type | Representation | Truthiness |
|---|---|---|
| `int` | `int64_t` | `!= 0` |
| `float` | `double` | `!= 0.0` |
| `bool` | `bool` | `true` / `false` |
| `string` | `std::string` | non-empty |
| `null` | `std::monostate` | `false` |
| `list` | `std::shared_ptr<std::vector<Value>>` | non-empty |
| `function` | `std::shared_ptr<Callable>` | `true` |

## Functions and Scopes

Functions are declared with `def` and capture their defining lexical scope. Variables declared with `let` are scoped to the innermost `{ ... }` block or function frame.

## Error Handling

Errors are reported to `stderr` with filename, 1-based line and column, source line snippet, caret highlight, and function call stack (for runtime errors), returning nonzero exit codes (`2` lexical, `3` syntax, `4` semantic, `5` runtime).

## Testing

```bash
make test         # Release build + CTest (unit tests + CLI/REPL integration tests)
make sanitizers   # Debug build with ASan + UBSan + CTest
```

See [docs/TESTING.md](docs/TESTING.md) for test coverage details.

## Verified Benchmarks

See [docs/BENCHMARKS.md](docs/BENCHMARKS.md) and `benchmarks/results_release.txt` / `benchmarks/results_debug.txt` for measured Apple Silicon M1 benchmarks.

## Limitations

- **Tree-walk execution**: Dragon v0.1.0 is an AST tree-walk interpreter; no bytecode VM, JIT, or native compiler is included yet.
- **Safety limits vs. sandboxing**: `--max-depth` and `--max-steps` guard against runaway recursion and infinite loops, but Dragon is not an OS-level security sandbox.
- **Single-file execution**: Multi-file `import` / package management is deferred to future releases.

## Roadmap

- **v0.2.0**: Local module `import` system with path containment and cycle detection, plus bytecode VM prototype.
- **v0.3.0**: Hash maps / dictionaries, standard library expansion, and debugger hooks.

## Contribution Instructions

1. Fork the repository and create a feature branch from `main`.
2. Build and run `make test` and `make sanitizers`.
3. Ensure all new language features include unit tests and documentation updates.
4. Open a Pull Request targeting `main`.

## License

MIT License. See [LICENSE](LICENSE).
