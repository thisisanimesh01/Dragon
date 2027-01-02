const cp = require("child_process");

function encodeLspFrame(payload) {
  const json = JSON.stringify(payload);
  const bytes = Buffer.from(json, "utf8");
  const header = Buffer.from(`Content-Length: ${bytes.length}\r\n\r\n`, "ascii");
  return Buffer.concat([header, bytes]);
}

function mapDiagnosticSeverity(vscodeApi, sev) {
  switch (sev) {
    case 1: return vscodeApi.DiagnosticSeverity.Error;
    case 2: return vscodeApi.DiagnosticSeverity.Warning;
    case 3: return vscodeApi.DiagnosticSeverity.Information;
    case 4: return vscodeApi.DiagnosticSeverity.Hint;
    default: return vscodeApi.DiagnosticSeverity.Error;
  }
}

function toVscodeRange(vscodeApi, r) {
  return new vscodeApi.Range(
    r.start.line,
    r.start.character,
    r.end.line,
    r.end.character
  );
}

function mapSymbolKind(vscodeApi, k) {
  const m = vscodeApi.SymbolKind;
  switch (k) {
    case 2: return m.Module;
    case 6: return m.Method;
    case 8: return m.Field;
    case 12: return m.Function;
    case 13: return m.Variable;
    case 14: return m.Constant;
    case 23: return m.Struct;
    default: return m.Variable;
  }
}

function mapCompletionKind(vscodeApi, k) {
  const m = vscodeApi.CompletionItemKind;
  switch (k) {
    case 2: return m.Method;
    case 3: return m.Function;
    case 5: return m.Field;
    case 6: return m.Variable;
    case 9: return m.Module;
    case 14: return m.Keyword;
    case 21: return m.Constant;
    case 22: return m.Struct;
    default: return m.Text;
  }
}

class DragonLspClient {
  constructor(vscodeApi, logger, getConfigFn, resolveExeFn) {
    this.vscode = vscodeApi;
    this.logger = logger;
    this.getConfig = getConfigFn;
    this.resolveExe = resolveExeFn;
    this.process = null;
    this.buffer = Buffer.alloc(0);
    this.nextId = 1;
    this.pending = new Map();
    this.diagnostics = vscodeApi.languages.createDiagnosticCollection("dragon");
    this.serverCapabilities = null;
    this.ready = false;
    this.stopping = false;
    this.restartTimestamps = [];
    this.providerDisposables = [];
    this.semanticLegend = new vscodeApi.SemanticTokensLegend(
      ["namespace", "type", "class", "struct", "parameter", "variable", "property", "function", "method", "keyword", "string", "number", "operator"],
      ["declaration", "readonly", "defaultLibrary"]
    );
  }

  registerProviders(context) {
    const v = this.vscode;
    const sel = { language: "dragon", scheme: "file" };
    const untitledSel = { language: "dragon", scheme: "untitled" };
    const docSel = [sel, untitledSel];

    this.providerDisposables.push(
      this.diagnostics,
      v.languages.registerCompletionItemProvider(
        docSel,
        {
          provideCompletionItems: async (doc, pos, token) => {
            if (!this.ready) return [];
            try {
              const res = await this.sendRequest("textDocument/completion", {
                textDocument: { uri: doc.uri.toString() },
                position: { line: pos.line, character: pos.character }
              }, token);
              const raw = Array.isArray(res) ? res : (res && res.items ? res.items : []);
              return raw.map((it) => {
                const item = new v.CompletionItem(it.label, mapCompletionKind(v, it.kind));
                if (it.detail) item.detail = it.detail;
                if (it.documentation && it.documentation.value) {
                  item.documentation = new v.MarkdownString(it.documentation.value);
                }
                if (it.insertText) {
                  item.insertText = it.insertTextFormat === 2
                    ? new v.SnippetString(it.insertText)
                    : it.insertText;
                }
                if (it.sortText) item.sortText = it.sortText;
                return item;
              });
            } catch {
              return [];
            }
          }
        },
        ".", "\"", "/"
      ),
      v.languages.registerHoverProvider(docSel, {
        provideHover: async (doc, pos, token) => {
          if (!this.ready) return null;
          try {
            const res = await this.sendRequest("textDocument/hover", {
              textDocument: { uri: doc.uri.toString() },
              position: { line: pos.line, character: pos.character }
            }, token);
            if (res && res.contents && res.contents.value) {
              const range = res.range ? toVscodeRange(v, res.range) : undefined;
              return new v.Hover(new v.MarkdownString(res.contents.value), range);
            }
          } catch {}
          return null;
        }
      }),
      v.languages.registerSignatureHelpProvider(
        docSel,
        {
          provideSignatureHelp: async (doc, pos, token) => {
            if (!this.ready) return null;
            try {
              const res = await this.sendRequest("textDocument/signatureHelp", {
                textDocument: { uri: doc.uri.toString() },
                position: { line: pos.line, character: pos.character }
              }, token);
              if (!res || !Array.isArray(res.signatures) || res.signatures.length === 0) return null;
              const help = new v.SignatureHelp();
              help.activeSignature = res.activeSignature || 0;
              help.activeParameter = res.activeParameter || 0;
              help.signatures = res.signatures.map((s) => {
                const info = new v.SignatureInformation(s.label, s.documentation || "");
                info.parameters = (s.parameters || []).map((p) => new v.ParameterInformation(p.label, p.documentation || ""));
                return info;
              });
              return help;
            } catch {
              return null;
            }
          }
        },
        "(", ","
      ),
      v.languages.registerDefinitionProvider(docSel, {
        provideDefinition: async (doc, pos, token) => {
          if (!this.ready) return null;
          try {
            const res = await this.sendRequest("textDocument/definition", {
              textDocument: { uri: doc.uri.toString() },
              position: { line: pos.line, character: pos.character }
            }, token);
            if (!res) return null;
            const locs = Array.isArray(res) ? res : [res];
            return locs.map((l) => new v.Location(v.Uri.parse(l.uri), toVscodeRange(v, l.range)));
          } catch {
            return null;
          }
        }
      }),
      v.languages.registerReferenceProvider(docSel, {
        provideReferences: async (doc, pos, ctx, token) => {
          if (!this.ready) return [];
          try {
            const res = await this.sendRequest("textDocument/references", {
              textDocument: { uri: doc.uri.toString() },
              position: { line: pos.line, character: pos.character },
              context: { includeDeclaration: !!ctx.includeDeclaration }
            }, token);
            return (res || []).map((l) => new v.Location(v.Uri.parse(l.uri), toVscodeRange(v, l.range)));
          } catch {
            return [];
          }
        }
      }),
      v.languages.registerDocumentHighlightProvider(docSel, {
        provideDocumentHighlights: async (doc, pos, token) => {
          if (!this.ready) return [];
          try {
            const res = await this.sendRequest("textDocument/documentHighlight", {
              textDocument: { uri: doc.uri.toString() },
              position: { line: pos.line, character: pos.character }
            }, token);
            return (res || []).map((h) => {
              const kind = h.kind === 3
                ? v.DocumentHighlightKind.Write
                : h.kind === 2
                  ? v.DocumentHighlightKind.Read
                  : v.DocumentHighlightKind.Text;
              return new v.DocumentHighlight(toVscodeRange(v, h.range), kind);
            });
          } catch {
            return [];
          }
        }
      }),
      v.languages.registerDocumentSymbolProvider(docSel, {
        provideDocumentSymbols: async (doc, token) => {
          if (!this.ready) return [];
          const convert = (s) => {
            const sym = new v.DocumentSymbol(
              s.name,
              s.detail || "",
              mapSymbolKind(v, s.kind),
              toVscodeRange(v, s.range),
              toVscodeRange(v, s.selectionRange || s.range)
            );
            if (Array.isArray(s.children)) {
              sym.children = s.children.map(convert);
            }
            return sym;
          };
          try {
            const res = await this.sendRequest("textDocument/documentSymbol", {
              textDocument: { uri: doc.uri.toString() }
            }, token);
            return (res || []).map(convert);
          } catch {
            return [];
          }
        }
      }),
      v.languages.registerWorkspaceSymbolProvider({
        provideWorkspaceSymbols: async (query, token) => {
          if (!this.ready) return [];
          try {
            const res = await this.sendRequest("workspace/symbol", { query: query || "" }, token);
            return (res || []).map((s) => new v.SymbolInformation(
              s.name,
              mapSymbolKind(v, s.kind),
              s.containerName || "",
              new v.Location(v.Uri.parse(s.location.uri), toVscodeRange(v, s.location.range))
            ));
          } catch {
            return [];
          }
        }
      }),
      v.languages.registerDocumentSemanticTokensProvider(docSel, {
        provideDocumentSemanticTokens: async (doc, token) => {
          if (!this.ready) return null;
          try {
            const res = await this.sendRequest("textDocument/semanticTokens/full", {
              textDocument: { uri: doc.uri.toString() }
            }, token);
            if (!res || !Array.isArray(res.data)) return null;
            return new v.SemanticTokens(new Uint32Array(res.data));
          } catch {
            return null;
          }
        }
      }, this.semanticLegend),
      v.languages.registerRenameProvider(docSel, {
        prepareRename: async (doc, pos, token) => {
          if (!this.ready) throw new Error("Dragon LSP is not running");
          const res = await this.sendRequest("textDocument/prepareRename", {
            textDocument: { uri: doc.uri.toString() },
            position: { line: pos.line, character: pos.character }
          }, token);
          return { range: toVscodeRange(v, res.range), placeholder: res.placeholder };
        },
        provideRenameEdits: async (doc, pos, newName, token) => {
          if (!this.ready) return null;
          const res = await this.sendRequest("textDocument/rename", {
            textDocument: { uri: doc.uri.toString() },
            position: { line: pos.line, character: pos.character },
            newName
          }, token);
          if (!res || !res.changes) return null;
          const edit = new v.WorkspaceEdit();
          for (const [uriStr, edits] of Object.entries(res.changes)) {
            const uri = v.Uri.parse(uriStr);
            for (const e of edits) {
              edit.replace(uri, toVscodeRange(v, e.range), e.newText);
            }
          }
          return edit;
        }
      }),
      v.languages.registerCodeActionsProvider(docSel, {
        provideCodeActions: async (doc, range, ctx, token) => {
          if (!this.ready) return [];
          try {
            const res = await this.sendRequest("textDocument/codeAction", {
              textDocument: { uri: doc.uri.toString() },
              range: {
                start: { line: range.start.line, character: range.start.character },
                end: { line: range.end.line, character: range.end.character }
              },
              context: { diagnostics: [] }
            }, token);
            return (res || []).map((a) => {
              const act = new v.CodeAction(a.title, v.CodeActionKind.QuickFix);
              if (a.edit && a.edit.changes) {
                const edit = new v.WorkspaceEdit();
                for (const [uriStr, edits] of Object.entries(a.edit.changes)) {
                  const uri = v.Uri.parse(uriStr);
                  for (const e of edits) {
                    edit.replace(uri, toVscodeRange(v, e.range), e.newText);
                  }
                }
                act.edit = edit;
              }
              return act;
            });
          } catch {
            return [];
          }
        }
      })
    );

    context.subscriptions.push(...this.providerDisposables);
  }

  async start() {
    const cfg = this.getConfig();
    if (!cfg.lspEnabled) {
      this.logger.info("Dragon LSP disabled by configuration.");
      return false;
    }
    if (!cfg.isTrusted) {
      this.logger.info("Dragon LSP paused in untrusted workspace.");
      return false;
    }
    if (this.process && !this.process.killed) return true;

    const exe = await this.resolveExe();
    if (!exe.found) {
      this.logger.warn(exe.error);
      return false;
    }

    this.stopping = false;
    this.ready = false;
    this.buffer = Buffer.alloc(0);

    try {
      this.logger.info(`Starting Dragon LSP: ${exe.path} lsp (v${exe.version || "unknown"})`);
      const proc = cp.spawn(exe.path, ["lsp"], {
        stdio: ["pipe", "pipe", "pipe"],
        windowsHide: true
      });
      this.process = proc;

      proc.stdout.on("data", (chunk) => this._onStdout(chunk));
      proc.stderr.on("data", (chunk) => {
        const msg = chunk.toString("utf8").trim();
        if (msg) this.logger.debug(`[lsp stderr] ${msg}`);
      });
      proc.on("error", (err) => {
        this.logger.error(`Dragon LSP process error: ${err.message}`);
        this._rejectAllPending(err);
      });
      proc.on("exit", (code, signal) => {
        this.logger.warn(`Dragon LSP exited (code=${code}, signal=${signal})`);
        this.ready = false;
        this.process = null;
        this._rejectAllPending(new Error("Dragon LSP exited"));
        if (!this.stopping) {
          this._maybeAutoRestart();
        }
      });

      const rootUri = this.vscode.workspace.workspaceFolders?.[0]?.uri.toString() || null;
      const initResult = await this.sendRequest("initialize", {
        processId: process.pid,
        rootUri,
        capabilities: {
          general: { positionEncodings: ["utf-16"] },
          textDocument: {
            completion: { completionItem: { snippetSupport: true } }
          }
        }
      });
      this.serverCapabilities = initResult?.capabilities || {};
      this.sendNotification("initialized", {});
      this.ready = true;
      this.logger.info("Dragon LSP initialized.");

      // Sync all open Dragon documents
      for (const doc of this.vscode.workspace.textDocuments) {
        if (doc.languageId === "dragon") {
          this.didOpen(doc);
        }
      }
      return true;
    } catch (err) {
      this.logger.error(`Dragon LSP startup failed: ${err.message}`);
      await this.stop();
      return false;
    }
  }

  _maybeAutoRestart() {
    const now = Date.now();
    this.restartTimestamps = this.restartTimestamps.filter((t) => now - t < 60000);
    if (this.restartTimestamps.length >= 3) {
      this.logger.error("Dragon LSP crashed 3 times in 60s; auto-restart paused.");
      this.vscode.window.showErrorMessage("Dragon Language Server crashed repeatedly. Use 'Dragon: Restart Language Server' to retry.");
      return;
    }
    this.restartTimestamps.push(now);
    setTimeout(() => {
      if (!this.stopping) {
        this.start();
      }
    }, 500);
  }

  async stop() {
    this.stopping = true;
    this.ready = false;
    const proc = this.process;
    if (!proc) return;
    try {
      await Promise.race([
        this.sendRequest("shutdown", null).catch(() => {}),
        new Promise((r) => setTimeout(r, 800))
      ]);
      this.sendNotification("exit", null);
    } catch {}
    this.process = null;
    this._rejectAllPending(new Error("Dragon LSP stopped"));
    if (!proc.killed) {
      setTimeout(() => {
        try {
          if (!proc.killed) proc.kill();
        } catch {}
      }, 300);
    }
  }

  async restart() {
    this.restartTimestamps = [];
    await this.stop();
    return this.start();
  }

  didOpen(doc) {
    if (!this.ready || doc.languageId !== "dragon") return;
    this.sendNotification("textDocument/didOpen", {
      textDocument: {
        uri: doc.uri.toString(),
        languageId: "dragon",
        version: doc.version,
        text: doc.getText()
      }
    });
  }

  didChange(event) {
    if (!this.ready || event.document.languageId !== "dragon") return;
    const changes = event.contentChanges.map((ch) => ({
      range: {
        start: { line: ch.range.start.line, character: ch.range.start.character },
        end: { line: ch.range.end.line, character: ch.range.end.character }
      },
      text: ch.text
    }));
    this.sendNotification("textDocument/didChange", {
      textDocument: { uri: event.document.uri.toString(), version: event.document.version },
      contentChanges: changes
    });
  }

  didClose(doc) {
    if (!this.ready || doc.languageId !== "dragon") return;
    this.diagnostics.delete(doc.uri);
    this.sendNotification("textDocument/didClose", {
      textDocument: { uri: doc.uri.toString() }
    });
  }

  didChangeWatchedFiles(changes) {
    if (!this.ready || !Array.isArray(changes) || changes.length === 0) return;
    this.sendNotification("workspace/didChangeWatchedFiles", { changes });
  }

  sendNotification(method, params) {
    if (!this.process || !this.process.stdin || this.process.killed) return;
    try {
      this.process.stdin.write(encodeLspFrame({ jsonrpc: "2.0", method, params }));
    } catch (err) {
      this.logger.warn(`LSP write error (${method}): ${err.message}`);
    }
  }

  sendRequest(method, params, cancellationToken) {
    return new Promise((resolve, reject) => {
      if (!this.process || !this.process.stdin || this.process.killed) {
        reject(new Error("Dragon LSP server is not running"));
        return;
      }
      const id = this.nextId++;
      const timer = setTimeout(() => {
        if (this.pending.has(id)) {
          this.pending.delete(id);
          reject(new Error(`LSP request timeout: ${method}`));
        }
      }, 5000);

      let cancelSub = null;
      if (cancellationToken && typeof cancellationToken.onCancellationRequested === "function") {
        cancelSub = cancellationToken.onCancellationRequested(() => {
          this.sendNotification("$/cancelRequest", { id });
        });
      }

      this.pending.set(id, { resolve, reject, timer, cancelSub });
      try {
        this.process.stdin.write(encodeLspFrame({ jsonrpc: "2.0", id, method, params }));
      } catch (err) {
        clearTimeout(timer);
        if (cancelSub) cancelSub.dispose();
        this.pending.delete(id);
        reject(err);
      }
    });
  }

  _rejectAllPending(err) {
    for (const [id, entry] of this.pending.entries()) {
      clearTimeout(entry.timer);
      if (entry.cancelSub) entry.cancelSub.dispose();
      entry.reject(err);
      this.pending.delete(id);
    }
  }

  _onStdout(chunk) {
    this.buffer = Buffer.concat([this.buffer, chunk]);
    while (true) {
      const headerEnd = this.buffer.indexOf("\r\n\r\n");
      if (headerEnd === -1) break;
      const headerText = this.buffer.slice(0, headerEnd).toString("ascii");
      const match = /Content-Length:\s*(\d+)/i.exec(headerText);
      if (!match) {
        this.buffer = this.buffer.slice(headerEnd + 4);
        continue;
      }
      const contentLength = parseInt(match[1], 10);
      const totalLen = headerEnd + 4 + contentLength;
      if (this.buffer.length < totalLen) break;

      const bodyText = this.buffer.slice(headerEnd + 4, totalLen).toString("utf8");
      this.buffer = this.buffer.slice(totalLen);

      try {
        const msg = JSON.parse(bodyText);
        if (msg.id !== undefined && this.pending.has(msg.id)) {
          const entry = this.pending.get(msg.id);
          clearTimeout(entry.timer);
          if (entry.cancelSub) entry.cancelSub.dispose();
          this.pending.delete(msg.id);
          if (msg.error) {
            entry.reject(new Error(msg.error.message || `LSP error ${msg.error.code}`));
          } else {
            entry.resolve(msg.result);
          }
        } else if (msg.method === "textDocument/publishDiagnostics" && msg.params) {
          const cfg = this.getConfig();
          const uri = this.vscode.Uri.parse(msg.params.uri);
          if (!cfg.diagnosticsEnabled) {
            this.diagnostics.set(uri, []);
            continue;
          }
          const diags = (msg.params.diagnostics || []).map((d) => {
            const diag = new this.vscode.Diagnostic(
              toVscodeRange(this.vscode, d.range),
              d.message,
              mapDiagnosticSeverity(this.vscode, d.severity)
            );
            if (d.code) diag.code = d.code;
            if (d.source) diag.source = d.source;
            return diag;
          });
          this.diagnostics.set(uri, diags);
        }
      } catch (err) {
        this.logger.warn(`Malformed LSP message ignored: ${err.message}`);
      }
    }
  }
}

module.exports = {
  DragonLspClient,
  encodeLspFrame,
  mapDiagnosticSeverity,
  mapSymbolKind,
  mapCompletionKind
};
