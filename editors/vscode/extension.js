const vscode = require("vscode");
const cp = require("child_process");

let lspProcess = null;
let lspBuffer = Buffer.alloc(0);
let nextRequestId = 1;
const pendingRequests = new Map();
let diagnosticCollection = null;

function getDragonPath() {
  if (!vscode.workspace.isTrusted) {
    return "dragon";
  }
  return vscode.workspace.getConfiguration("dragon").get("executablePath", "dragon");
}

function sendLspMessage(payload) {
  if (!lspProcess || !lspProcess.stdin || lspProcess.killed) return;
  const json = JSON.stringify(payload);
  const bytes = Buffer.from(json, "utf8");
  const header = `Content-Length: ${bytes.length}\r\n\r\n`;
  lspProcess.stdin.write(header);
  lspProcess.stdin.write(bytes);
}

function sendLspRequest(method, params) {
  return new Promise((resolve, reject) => {
    if (!lspProcess || lspProcess.killed) {
      reject(new Error("Dragon LSP server is not running"));
      return;
    }
    const id = nextRequestId++;
    pendingRequests.set(id, { resolve, reject });
    sendLspMessage({ jsonrpc: "2.0", id, method, params });
    setTimeout(() => {
      if (pendingRequests.has(id)) {
        pendingRequests.delete(id);
        reject(new Error(`LSP request timeout: ${method}`));
      }
    }, 3000);
  });
}

function handleLspData(chunk) {
  lspBuffer = Buffer.concat([lspBuffer, chunk]);
  while (true) {
    const headerEnd = lspBuffer.indexOf("\r\n\r\n");
    if (headerEnd === -1) break;
    const headerText = lspBuffer.slice(0, headerEnd).toString("ascii");
    const match = /Content-Length:\s*(\d+)/i.exec(headerText);
    if (!match) {
      lspBuffer = lspBuffer.slice(headerEnd + 4);
      continue;
    }
    const contentLength = parseInt(match[1], 10);
    const totalLen = headerEnd + 4 + contentLength;
    if (lspBuffer.length < totalLen) break;

    const bodyText = lspBuffer.slice(headerEnd + 4, totalLen).toString("utf8");
    lspBuffer = lspBuffer.slice(totalLen);

    try {
      const msg = JSON.parse(bodyText);
      if (msg.id !== undefined && pendingRequests.has(msg.id)) {
        const { resolve } = pendingRequests.get(msg.id);
        pendingRequests.delete(msg.id);
        resolve(msg.result);
      } else if (msg.method === "textDocument/publishDiagnostics" && msg.params && diagnosticCollection) {
        const uri = vscode.Uri.parse(msg.params.uri);
        const diags = (msg.params.diagnostics || []).map((d) => {
          const range = new vscode.Range(
            d.range.start.line,
            d.range.start.character,
            d.range.end.line,
            d.range.end.character
          );
          return new vscode.Diagnostic(range, d.message, vscode.DiagnosticSeverity.Error);
        });
        diagnosticCollection.set(uri, diags);
      }
    } catch (_err) {
      // Ignore malformed JSON-RPC frame
    }
  }
}

function startLsp(context) {
  const enableLsp = vscode.workspace.getConfiguration("dragon").get("lsp.enable", true);
  if (!enableLsp || !vscode.workspace.isTrusted) return;

  diagnosticCollection = vscode.languages.createDiagnosticCollection("dragon");
  context.subscriptions.push(diagnosticCollection);

  try {
    lspProcess = cp.spawn(getDragonPath(), ["lsp"], { stdio: ["pipe", "pipe", "pipe"] });
    lspProcess.stdout.on("data", handleLspData);
    lspProcess.on("error", (err) => {
      vscode.window.showWarningMessage(`Dragon LSP failed to start: ${err.message}`);
    });
    sendLspRequest("initialize", {
      processId: process.pid,
      rootUri: vscode.workspace.workspaceFolders?.[0]?.uri.toString() || null,
      capabilities: {}
    }).catch(() => {});
  } catch (err) {
    vscode.window.showWarningMessage(`Dragon LSP launch error: ${err.message}`);
  }
}

function runDragonFile(engineFlag) {
  if (!vscode.workspace.isTrusted) {
    vscode.window.showWarningMessage("Dragon execution is disabled in untrusted workspaces.");
    return;
  }
  const editor = vscode.window.activeTextEditor;
  if (!editor) return;
  const exec = new vscode.ProcessExecution(getDragonPath(), [engineFlag, editor.document.fileName]);
  const task = new vscode.Task(
    { type: "dragon" },
    vscode.TaskScope.Workspace,
    `Dragon (${engineFlag})`,
    "dragon",
    exec
  );
  vscode.tasks.executeTask(task);
}

function activate(context) {
  startLsp(context);

  context.subscriptions.push(
    vscode.workspace.onDidOpenTextDocument((doc) => {
      if (doc.languageId === "dragon") {
        sendLspMessage({
          jsonrpc: "2.0",
          method: "textDocument/didOpen",
          params: { textDocument: { uri: doc.uri.toString(), languageId: "dragon", version: doc.version, text: doc.getText() } }
        });
      }
    }),
    vscode.workspace.onDidChangeTextDocument((e) => {
      if (e.document.languageId === "dragon") {
        sendLspMessage({
          jsonrpc: "2.0",
          method: "textDocument/didChange",
          params: { textDocument: { uri: e.document.uri.toString(), version: e.document.version }, contentChanges: [{ text: e.document.getText() }] }
        });
      }
    }),
    vscode.workspace.onDidCloseTextDocument((doc) => {
      if (doc.languageId === "dragon") {
        sendLspMessage({
          jsonrpc: "2.0",
          method: "textDocument/didClose",
          params: { textDocument: { uri: doc.uri.toString() } }
        });
      }
    }),
    vscode.languages.registerDocumentFormattingEditProvider("dragon", {
      provideDocumentFormattingEdits(document) {
        return new Promise((resolve) => {
          const proc = cp.spawn(getDragonPath(), ["fmt", "--stdin"]);
          let stdout = "";
          proc.stdout.on("data", (d) => { stdout += d.toString("utf8"); });
          proc.on("close", (code) => {
            if (code !== 0 || !stdout) return resolve([]);
            const fullRange = new vscode.Range(
              document.positionAt(0),
              document.positionAt(document.getText().length)
            );
            resolve([vscode.TextEdit.replace(fullRange, stdout)]);
          });
          proc.on("error", () => resolve([]));
          proc.stdin.end(document.getText());
        });
      }
    }),
    vscode.languages.registerCompletionItemProvider("dragon", {
      async provideCompletionItems(document, position) {
        try {
          const res = await sendLspRequest("textDocument/completion", {
            textDocument: { uri: document.uri.toString() },
            position: { line: position.line, character: position.character }
          });
          const rawItems = Array.isArray(res) ? res : (res && res.items ? res.items : []);
          return rawItems.map((it) => {
            const item = new vscode.CompletionItem(it.label, it.kind || vscode.CompletionItemKind.Keyword);
            if (it.detail) item.detail = it.detail;
            if (it.documentation && it.documentation.value) {
              item.documentation = new vscode.MarkdownString(it.documentation.value);
            }
            return item;
          });
        } catch {
          return [];
        }
      }
    }),
    vscode.languages.registerHoverProvider("dragon", {
      async provideHover(document, position) {
        try {
          const res = await sendLspRequest("textDocument/hover", {
            textDocument: { uri: document.uri.toString() },
            position: { line: position.line, character: position.character }
          });
          if (res && res.contents && res.contents.value) {
            return new vscode.Hover(new vscode.MarkdownString(res.contents.value));
          }
        } catch {}
        return null;
      }
    }),
    vscode.languages.registerDocumentSymbolProvider("dragon", {
      async provideDocumentSymbols(document) {
        try {
          const res = await sendLspRequest("textDocument/documentSymbol", {
            textDocument: { uri: document.uri.toString() }
          });
          return (res || []).map((s) => {
            const r = new vscode.Range(s.range.start.line, s.range.start.character, s.range.end.line, s.range.end.character);
            return new vscode.DocumentSymbol(s.name, "", vscode.SymbolKind.Function, r, r);
          });
        } catch {
          return [];
        }
      }
    }),
    vscode.commands.registerCommand("dragon.runFile", () => runDragonFile("--engine=tree")),
    vscode.commands.registerCommand("dragon.runFileVm", () => runDragonFile("--engine=vm")),
    vscode.commands.registerCommand("dragon.formatFile", () => vscode.commands.executeCommand("editor.action.formatDocument")),
    vscode.commands.registerCommand("dragon.lintFile", () => {
      if (!vscode.workspace.isTrusted) return;
      const editor = vscode.window.activeTextEditor;
      if (!editor) return;
      cp.execFile(getDragonPath(), ["lint", editor.document.fileName], (_err, stdout, stderr) => {
        const msg = (stdout || stderr || "No lint warnings.").trim();
        vscode.window.showInformationMessage(msg);
      });
    })
  );
}

function deactivate() {
  if (lspProcess && !lspProcess.killed) {
    sendLspRequest("shutdown", null)
      .catch(() => {})
      .finally(() => {
        sendLspMessage({ jsonrpc: "2.0", method: "exit", params: null });
        if (lspProcess) lspProcess.kill();
      });
  }
}

module.exports = { activate, deactivate };
