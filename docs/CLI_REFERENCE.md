# Dragon CLI Reference

## Synopsis

```text
dragon [options] <file.drn>
dragon [--repl] [options]
```

## Options

| Flag | Description |
|---|---|
| `-h`, `--help` | Print usage information and exit (`0`). |
| `-v`, `--version` | Print `dragon 0.1.0` and exit (`0`). |
| `--repl` | Start the interactive Read-Eval-Print Loop. |
| `--check <file>` | Run lexer, parser, and semantic analyzer without executing. |
| `--dump-tokens <file>` | Print tokenized stream with line/column positions. |
| `--dump-ast <file>` | Print indented Abstract Syntax Tree. |
| `--max-depth <n>` | Set maximum parser nesting and call stack depth (`1..1024`, default: `256`). |
| `--max-steps <n>` | Set execution step budget (default: `10000000`; `0` = unlimited). |
| `--sandbox-root <d>` | Restrict module imports, `std/fs`, and `std/process` `cwd` to `<d>`. |
| `--module-path <d>` | Add module search directory. |
| `--allow-net` | Authorize `std/net` TCP networking (denied by default). |
| `--allow-net-host <h>` | Authorize `std/net` only for host `<h>` (repeatable). |
| `--allow-http` | Authorize `std/http` HTTP/HTTPS requests (denied by default). |
| `--allow-http-host <h>` | Authorize `std/http` only for host `<h>` (repeatable). |
| `--allow-env` | Authorize `std/system` environment variable access (denied by default). |
| `--allow-process` | Authorize `std/process` child-process execution (denied by default). |
| `--allow-exec <exe>` | Authorize `std/process` only for executable `<exe>` (repeatable). |
| `--read-only-fs` | Deny `std/fs` write, copy, rename, mkdir, and remove operations. |
| `--deny-fs` | Deny all `std/fs` operations. |
| `--max-workers <n>` | Set `std/task` worker pool size (`1..8`, default: `4`). |

## Exit Codes

| Code | Meaning |
|---|---|
| `0` | Success |
| `1` | CLI argument or file I/O error (e.g., missing file, >16 MiB file) |
| `2` | Lexical error (unrecognized character, unterminated string, invalid escape, malformed number) |
| `3` | Syntax error (unexpected token, mismatched delimiter, parser depth exceeded) |
| `4` | Semantic error (`return` outside function, `break`/`continue` outside loop, invalid assignment target, duplicate parameter) |
| `5` | Runtime error (division by zero, undefined variable, type mismatch, index out of bounds, call depth or step budget exceeded) |
