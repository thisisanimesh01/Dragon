const assert = require("assert");
const fs = require("fs");
const os = require("os");
const path = require("path");

const { validateRuntimeArgs } = require("../src/config");
const { redactSensitive } = require("../src/logger");
const { discoverDragonExecutable, getCandidatePaths } = require("../src/discovery");
const { encodeLspFrame, mapDiagnosticSeverity, mapSymbolKind, mapCompletionKind } = require("../src/lspClient");

async function main() {
  const root = path.resolve(__dirname, "..");

  // 1. Validate JSON manifests & grammars
  for (const rel of [
    "package.json",
    "language-configuration.json",
    "syntaxes/dragon.tmLanguage.json",
    "snippets/dragon.json"
  ]) {
    const raw = fs.readFileSync(path.join(root, rel), "utf8");
    JSON.parse(raw);
  }

  // 2. Runtime args & workspace trust security validation
  assert.deepStrictEqual(validateRuntimeArgs(["--allow-net", "--opt-stats"], true), ["--opt-stats"]);
  assert.deepStrictEqual(validateRuntimeArgs(["--allow-http-host=127.0.0.1", "--allow-exec=/bin/sh"], true), []);
  assert.deepStrictEqual(validateRuntimeArgs(["--opt-stats"], false), []);
  assert.deepStrictEqual(validateRuntimeArgs(["bad\narg"], true), []);

  // 3. Log redaction
  const redacted = redactSensitive("Authorization: Bearer secret_token_123");
  assert(!redacted.includes("secret_token_123"), "Bearer token must be redacted");
  assert(redacted.includes("[REDACTED]"), "Redaction marker expected");

  // 4. Executable discovery (trusted repo build + missing path + spaces/Unicode)
  const repoBuildExe = path.resolve(root, "..", "..", "build", process.platform === "win32" ? "dragon.exe" : "dragon");
  if (fs.existsSync(repoBuildExe)) {
    const res = await discoverDragonExecutable({
      configuredPath: "",
      workspaceFolders: [{ uri: { fsPath: path.resolve(root, "..", "..") } }],
      isTrusted: true
    });
    assert.strictEqual(res.found, true, "Should discover repo build/dragon in trusted workspace");
    assert(res.version && res.version.length > 0, "Should probe dragon --version");

    // Copy to directory with space + Unicode to verify path handling
    const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "dragon path é "));
    try {
      const linkPath = path.join(tmpDir, process.platform === "win32" ? "dragon.exe" : "dragon");
      fs.copyFileSync(repoBuildExe, linkPath);
      if (process.platform !== "win32") fs.chmodSync(linkPath, 0o755);
      const spRes = await discoverDragonExecutable({
        configuredPath: linkPath,
        workspaceFolders: [],
        isTrusted: true
      });
      assert.strictEqual(spRes.found, true, "Should handle spaces and Unicode in executable path");
    } finally {
      fs.rmSync(tmpDir, { recursive: true, force: true });
    }
  }

  const candsUntrusted = getCandidatePaths({
    configuredPath: "",
    workspaceFolders: [{ uri: { fsPath: "/tmp/untrusted_ws" } }],
    isTrusted: false
  });
  assert(!candsUntrusted.some((c) => c.source === "workspace-build"), "Untrusted workspace build must not be searched");

  // 5. LSP framing & enum mappers
  const frame = encodeLspFrame({ jsonrpc: "2.0", id: 1, method: "initialize" }).toString("utf8");
  assert(frame.startsWith("Content-Length: "), "LSP frame must start with Content-Length");
  const mockVs = {
    DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2, Hint: 3 },
    SymbolKind: { Module: 1, Method: 5, Field: 7, Function: 11, Variable: 12, Constant: 13, Struct: 22 },
    CompletionItemKind: { Text: 0, Method: 1, Function: 2, Field: 4, Variable: 5, Module: 8, Keyword: 13, Constant: 20, Struct: 21 }
  };
  assert.strictEqual(mapDiagnosticSeverity(mockVs, 2), 1);
  assert.strictEqual(mapSymbolKind(mockVs, 23), 22);
  assert.strictEqual(mapCompletionKind(mockVs, 3), 2);

  console.log("[vscode-unit] All extension unit tests passed.");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
