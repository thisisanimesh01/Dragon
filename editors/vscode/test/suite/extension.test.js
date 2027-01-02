const assert = require("assert");
const fs = require("fs");
const os = require("os");
const path = require("path");
const vscode = require("vscode");

async function waitFor(fn, timeoutMs = 8000, intervalMs = 100) {
  const start = Date.now();
  while (Date.now() - start < timeoutMs) {
    const val = await fn();
    if (val) return val;
    await new Promise((r) => setTimeout(r, intervalMs));
  }
  return null;
}

async function runSuite() {
  const ext = vscode.extensions.getExtension("dragon-lang.dragon-language");
  assert(ext, "Dragon extension must be loaded");
  const api = await ext.activate();
  assert(api && api.getLspClient, "Extension must return test API");

  // 1. Verify commands registered
  const allCmds = await vscode.commands.getCommands(true);
  for (const cmd of [
    "dragon.runFile",
    "dragon.runFileTree",
    "dragon.runFileVm",
    "dragon.runFileVmO1",
    "dragon.stopRun",
    "dragon.restartLanguageServer",
    "dragon.formatFile",
    "dragon.lintFile",
    "dragon.checkInstallation",
    "dragon.showVersion",
    "dragon.configureExecutable",
    "dragon.showOutput"
  ]) {
    assert(allCmds.includes(cmd), `Command missing: ${cmd}`);
  }

  // 2. Verify LSP client started
  const lsp = api.getLspClient();
  const ready = await waitFor(() => lsp.ready === true, 8000);
  assert(ready, "Dragon LSP must become ready inside extension host");

  // 3. Create temp fixture file inside authorized workspace root & open in editor
  const wsRoot = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0]
    ? vscode.workspace.workspaceFolders[0].uri.fsPath
    : os.tmpdir();
  const tmpDir = fs.mkdtempSync(path.join(wsRoot, "dragon_ext_host_"));
  const drnFile = path.join(tmpDir, "sample.drn");
  const validCode =
    'import "std/math" as math\n' +
    "def double(n) {\n" +
    "    return n * 2\n" +
    "}\n" +
    'let tag = "😀"\n' +
    "let out = double(21) + math.sqrt(16)\n" +
    "say out\n";

  try {
    fs.writeFileSync(drnFile, validCode, "utf8");
    const doc = await vscode.workspace.openTextDocument(vscode.Uri.file(drnFile));
    await vscode.window.showTextDocument(doc);

    // Document symbols
    const syms = await waitFor(async () => {
      const r = await vscode.commands.executeCommand("vscode.executeDocumentSymbolProvider", doc.uri);
      return r && r.length >= 3 ? r : null;
    });
    assert(syms, "DocumentSymbolProvider must return Dragon symbols");

    // Hover on math.sqrt (line 5, col 28)
    const hovers = await waitFor(async () => {
      const r = await vscode.commands.executeCommand(
        "vscode.executeHoverProvider",
        doc.uri,
        new vscode.Position(5, 28)
      );
      return r && r.length > 0 ? r : null;
    });
    assert(hovers, "HoverProvider must return std/math.sqrt documentation");

    // Definition on double(21) (line 5, col 12)
    const defs = await waitFor(async () => {
      const r = await vscode.commands.executeCommand(
        "vscode.executeDefinitionProvider",
        doc.uri,
        new vscode.Position(5, 12)
      );
      return r && r.length > 0 ? r : null;
    });
    assert(defs, "DefinitionProvider must jump to def double");
    assert.strictEqual(defs[0].range.start.line, 1);

    // References on double (line 1, col 5)
    const refs = await waitFor(async () => {
      const r = await vscode.commands.executeCommand(
        "vscode.executeReferenceProvider",
        doc.uri,
        new vscode.Position(1, 5)
      );
      return r && r.length >= 2 ? r : null;
    });
    assert(refs, "ReferenceProvider must find declaration + call site");

    // Signature help inside math.sqrt(16) (line 5, col 33)
    const sigHelp = await waitFor(async () => {
      const r = await vscode.commands.executeCommand(
        "vscode.executeSignatureHelpProvider",
        doc.uri,
        new vscode.Position(5, 33)
      );
      return r && r.signatures && r.signatures.length > 0 ? r : null;
    });
    assert(sigHelp, "SignatureHelpProvider must return signature for math.sqrt");

    // Rename local symbol `out` -> `result`
    const renEdit = await vscode.commands.executeCommand(
      "vscode.executeDocumentRenameProvider",
      doc.uri,
      new vscode.Position(5, 4),
      "result"
    );
    assert(renEdit && renEdit.entries().length > 0, "RenameProvider must produce WorkspaceEdit");

    // Completion provider on math.
    const comps = await vscode.commands.executeCommand(
      "vscode.executeCompletionItemProvider",
      doc.uri,
      new vscode.Position(5, 28)
    );
    assert(comps && Array.isArray(comps.items) && comps.items.some((i) => i.label === "sqrt"),
      "CompletionItemProvider must include std/math.sqrt");

    // Formatting provider (VS Code normalizes empty edit arrays to undefined)
    const fmtEdits = await vscode.commands.executeCommand(
      "vscode.executeFormatDocumentProvider",
      doc.uri,
      { tabSize: 4, insertSpaces: true }
    );
    assert(fmtEdits === undefined || Array.isArray(fmtEdits), "Formatting provider must return edits or undefined");

    // Live diagnostics on invalid syntax
    const edit = new vscode.WorkspaceEdit();
    edit.insert(doc.uri, new vscode.Position(6, 0), "let broken = \n");
    await vscode.workspace.applyEdit(edit);
    const diags = await waitFor(() => {
      const d = vscode.languages.getDiagnostics(doc.uri);
      return d && d.length > 0 ? d : null;
    });
    assert(diags, "Live diagnostics must report syntax error on incomplete statement");

    // Restart LSP command
    await vscode.commands.executeCommand("dragon.restartLanguageServer");
    const restarted = await waitFor(() => lsp.ready === true, 8000);
    assert(restarted, "LSP must become ready again after restartLanguageServer");
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
}

module.exports = { runSuite };
