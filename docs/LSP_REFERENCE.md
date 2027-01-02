# Dragon Language Server Protocol (`dragon lsp`) Reference

`dragon lsp` provides a non-executing static-analysis Language Server Protocol (LSP) service over JSON-RPC 2.0 (`stdio`).

## Maturity & Scope
- **Status**: Advanced static-analysis LSP (Phase 6 M1); manual VS Code IDE host acceptance remains unverified until Phase 6 M2.
- **Safety Guarantee**: Static analysis runs **only** `Lexer`, `Parser`, `SemanticAnalyzer`, and AST/token indexers (`src/lsp_analysis.cpp`). It **never** executes Dragon programs, evaluates native callbacks, or triggers `std/fs`, `std/net`, `std/http`, or `std/process` side effects.

## Supported LSP Methods

| Method | Kind | Notes |
|---|---|---|
| `initialize` / `initialized` | Lifecycle | Negotiates `positionEncoding` (`utf-8` or `utf-16` default) and `snippetSupport`; indexes workspace `.drn` files within `rootUri`. |
| `shutdown` / `exit` | Lifecycle | Clean exit code `0` after `shutdown`; `1` if `exit` arrives before `shutdown`. |
| `$/cancelRequest` | Cancellation | Cancels queued request IDs with JSON-RPC `-32800`. |
| `workspace/didChangeConfiguration` | Workspace | Accepted notification. |
| `workspace/didChangeWatchedFiles` | Workspace | Updates/removes closed `.drn` files inside `rootPath` (unsaved editor buffers take precedence). |
| `textDocument/didOpen` | Sync | Analyzes opened document and publishes `textDocument/publishDiagnostics`. |
| `textDocument/didChange` | Sync | Supports incremental (`range` + `text`) and full-document sync; rejects stale versions. |
| `textDocument/didClose` | Sync | Clears diagnostics (`[]`) and reverts to bounded on-disk copy if in workspace. |
| `textDocument/completion` | Intelligence | Context-aware: `import "std/..."`, `module.<member>`, struct members, lexical locals/params, builtins, keywords, and all 21 stdlib modules (`src/stdlib_metadata.cpp`). |
| `textDocument/hover` | Intelligence | Markdown signatures, stdlib docs, permission requirements, and resource limits. |
| `textDocument/signatureHelp` | Intelligence | Active parameter tracking for user functions, builtins, and stdlib calls (including partial/incomplete calls). |
| `textDocument/definition` | Navigation | Lexical declarations and cross-file `import "./mod.drn"` / `mod.export` navigation. |
| `textDocument/references` | Navigation | Scope-identity references (distinguishes shadowed variables). |
| `textDocument/documentHighlight` | Navigation | Read/write highlights in the active document. |
| `textDocument/documentSymbol` | Navigation | Hierarchical symbols (structs with fields/methods, functions, variables, imports). |
| `workspace/symbol` | Navigation | Bounded symbol search across open and indexed `.drn` files. |
| `textDocument/semanticTokens/full` | Highlighting | Relative-encoded semantic tokens (`namespace`, `struct`, `parameter`, `variable`, `property`, `function`, `method`, `keyword`, `string`, `number`). |
| `textDocument/prepareRename` / `rename` | Refactoring | Lexical-identity rename with scope conflict detection, identifier validation, workspace containment, and refusal on dynamically resolved member expressions. |
| `textDocument/codeAction` | Quick Fix | Conservative quick fixes (e.g., typo suggestions for unknown `std/...` module imports). |

## Resource Limits & Containment
- **Max LSP message size**: `4 MiB` (`DragonLspServer::kMaxMessageBytes`)
- **Max JSON nesting depth**: `64`
- **Max document size**: `1 MiB` (`DocumentAnalysis::kMaxDocBytes`)
- **Max symbols per document**: `4096`
- **Max indexed workspace documents**: `512` (max depth `8`, symlinks skipped, `fs::weakly_canonical` root containment)

## Verification & Benchmarks
- **Unit tests**: `phase3_m3_ast_lsp_and_tooling_coverage`, `phase6_m1_advanced_lsp` in `tests/unit_tests.cpp`
- **Fuzzing**: 5,000 LSP framing/JSON-RPC/Unicode/incomplete-source iterations in `tests/fuzz_smoke.cpp` (50,500 total)
- **Benchmarks**: `./benchmarks/run_lsp_benchmarks.sh` -> `benchmarks/lsp_results.json` / `benchmarks/lsp_results.txt`
- **Demos**: `demo/test_cases/41_language_server_symbols.drn`..`43_standard_library_intelligence.drn` and `demo/lsp_verify.py`
