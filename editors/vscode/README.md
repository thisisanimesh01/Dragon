# Dragon Language VS Code Extension

Professional VS Code support for the **Dragon** (`.drn`) programming language:

- **Static-Analysis LSP (`dragon lsp`)**: Completion (keywords, locals, structs, and all 21 stdlib modules), hover docs, signature help, live diagnostics, go-to-definition, find references, document/workspace symbols, document highlights, semantic tokens, prepare/rename, and quick-fix code actions.
- **Syntax & Editing**: TextMate grammar (`syntaxes/dragon.tmLanguage.json`), bracket matching, auto-closing pairs, folding, on-enter indentation, and snippets (`snippets/dragon.json`).
- **Safe Execution & Tooling**: Non-shell process runner (`--engine=tree`, `--engine=vm -O0`, `--engine=vm -O1`), stop running program, `dragon fmt --stdin` formatting, and `dragon lint`.
- **Workspace Trust & Security**: Untrusted workspaces disable code execution, workspace-configured binaries, formatting, linting, and LSP process launch. Sensitive runtime permission flags (`--allow-net`, `--allow-http`, `--allow-env`, `--allow-process`, `--allow-exec`) are never silently granted.

## Commands

- `Dragon: Run File (Default Engine)` (`dragon.runFile`)
- `Dragon: Run File (Tree-Walk)` (`dragon.runFileTree`)
- `Dragon: Run File (Bytecode VM -O0)` (`dragon.runFileVm`)
- `Dragon: Run File (Bytecode VM -O1)` (`dragon.runFileVmO1`)
- `Dragon: Stop Running Program` (`dragon.stopRun`)
- `Dragon: Restart Language Server` (`dragon.restartLanguageServer`)
- `Dragon: Format Document` (`dragon.formatFile`)
- `Dragon: Lint File` (`dragon.lintFile`)
- `Dragon: Check Installation` (`dragon.checkInstallation`)
- `Dragon: Show Runtime Version` (`dragon.showVersion`)
- `Dragon: Configure Executable Path` (`dragon.configureExecutable`)
- `Dragon: Show Language Server Output` (`dragon.showOutput`)

## Settings

- `dragon.executablePath`: Explicit path to `dragon` (empty = automatic discovery via `PATH`, standard install dirs, or trusted workspace `build/dragon`).
- `dragon.execution.defaultEngine`: `"tree"` (default) or `"vm"`.
- `dragon.execution.optimizationLevel`: `"-O0"` (default) or `"-O1"`.
- `dragon.execution.runtimeArgs`: Extra safe CLI flags (sensitive permission flags blocked).
- `dragon.lsp.enable`: Enable `dragon lsp` client (default `true`).
- `dragon.diagnostics.enable`: Enable live LSP diagnostics (default `true`).
- `dragon.formatting.onSave`: Format on save (default `false`).
- `dragon.logging.level`: `"error"`, `"warn"`, `"info"` (default), or `"debug"`.

## Local VSIX Packaging & Installation

```bash
cd editors/vscode
npx @vscode/vsce package --allow-missing-repository -o dragon-language-0.4.0.vsix
code --install-extension dragon-language-0.4.0.vsix
```

## Testing

```bash
# Pure Node unit tests
node editors/vscode/test/unit.test.js

# VS Code Extension-Host integration tests (with dragon on PATH)
code --wait --new-window --user-data-dir=/tmp/u --extensions-dir=/tmp/e \
  --disable-workspace-trust \
  --extensionDevelopmentPath="$PWD/editors/vscode" \
  --extensionTestsPath="$PWD/editors/vscode/test/suite/index.js" \
  /path/to/trusted/workspace
```
