# Dragon Language VS Code Extension

Provides `.drn` syntax highlighting, bracket/comment configuration, snippets, and commands to run (`--engine=tree` / `--engine=vm`), format (`dragon fmt`), and lint (`dragon lint`) Dragon files.

## Configuration

- `dragon.executablePath`: Path to the `dragon` binary (default `"dragon"` from `PATH`).
- `dragon.lsp.enable`: Enable `dragon lsp` integration (default `true`).

## Packaging

```bash
cd editors/vscode
npx @vscode/vsce package   # Generates dragon-language-0.2.0.vsix when vsce is installed
```
