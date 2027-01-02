const vscode = require("vscode");
const { getDragonConfig } = require("./src/config");
const { DragonLogger } = require("./src/logger");
const { discoverDragonExecutable } = require("./src/discovery");
const { DragonLspClient } = require("./src/lspClient");
const { DragonRunner } = require("./src/runner");
const { registerCommands } = require("./src/commands");

let activeLspClient = null;
let activeRunner = null;

async function activate(context) {
  const lspOutputChannel = vscode.window.createOutputChannel("Dragon Language Server");
  const runOutputChannel = vscode.window.createOutputChannel("Dragon Run");
  context.subscriptions.push(lspOutputChannel, runOutputChannel);

  const getConfig = () => getDragonConfig(vscode);
  const logger = new DragonLogger(lspOutputChannel, () => getConfig().logLevel);

  const resolveExe = () => {
    const cfg = getConfig();
    return discoverDragonExecutable({
      configuredPath: cfg.executablePath,
      workspaceFolders: vscode.workspace.workspaceFolders,
      isTrusted: cfg.isTrusted
    });
  };

  const lspClient = new DragonLspClient(vscode, logger, getConfig, resolveExe);
  const runner = new DragonRunner(vscode, logger, runOutputChannel);
  activeLspClient = lspClient;
  activeRunner = runner;

  lspClient.registerProviders(context);

  registerCommands(context, {
    vscode,
    logger,
    getConfig,
    resolveExe,
    lspClient,
    runner
  });

  // Document formatting provider
  context.subscriptions.push(
    vscode.languages.registerDocumentFormattingEditProvider(
      [{ language: "dragon", scheme: "file" }, { language: "dragon", scheme: "untitled" }],
      {
        provideDocumentFormattingEdits: async (document) => {
          if (!vscode.workspace.isTrusted) return [];
          const exe = await resolveExe();
          if (!exe.found) return [];
          const formatted = await runner.formatText(exe.path, document.getText());
          if (!formatted || formatted === document.getText()) return [];
          const fullRange = new vscode.Range(
            document.positionAt(0),
            document.positionAt(document.getText().length)
          );
          return [vscode.TextEdit.replace(fullRange, formatted)];
        }
      }
    ),
    vscode.workspace.onDidOpenTextDocument((doc) => lspClient.didOpen(doc)),
    vscode.workspace.onDidChangeTextDocument((e) => lspClient.didChange(e)),
    vscode.workspace.onDidCloseTextDocument((doc) => lspClient.didClose(doc)),
    vscode.workspace.onWillSaveTextDocument((e) => {
      if (e.document.languageId !== "dragon") return;
      const cfg = getConfig();
      if (!cfg.formatOnSave || !cfg.isTrusted) return;
      e.waitUntil(
        (async () => {
          const exe = await resolveExe();
          if (!exe.found) return [];
          const formatted = await runner.formatText(exe.path, e.document.getText());
          if (!formatted || formatted === e.document.getText()) return [];
          const fullRange = new vscode.Range(
            e.document.positionAt(0),
            e.document.positionAt(e.document.getText().length)
          );
          return [vscode.TextEdit.replace(fullRange, formatted)];
        })()
      );
    }),
    vscode.workspace.onDidChangeConfiguration(async (e) => {
      if (e.affectsConfiguration("dragon.executablePath") || e.affectsConfiguration("dragon.lsp.enable")) {
        await lspClient.restart();
      } else if (e.affectsConfiguration("dragon")) {
        lspClient.sendNotification("workspace/didChangeConfiguration", { settings: getConfig() });
      }
    }),
    vscode.workspace.onDidGrantWorkspaceTrust(async () => {
      logger.info("Workspace trust granted; starting Dragon Language Server.");
      await lspClient.restart();
    })
  );

  // Watch .drn files in trusted workspaces
  const watcher = vscode.workspace.createFileSystemWatcher("**/*.drn");
  const forwardWatch = (uri, type) => {
    lspClient.didChangeWatchedFiles([{ uri: uri.toString(), type }]);
  };
  context.subscriptions.push(
    watcher,
    watcher.onDidCreate((uri) => forwardWatch(uri, 1)),
    watcher.onDidChange((uri) => forwardWatch(uri, 2)),
    watcher.onDidDelete((uri) => forwardWatch(uri, 3))
  );

  // Start LSP asynchronously so activation returns immediately
  void lspClient.start();

  return {
    getLspClient: () => lspClient,
    getRunner: () => runner,
    resolveExe
  };
}

async function deactivate() {
  if (activeRunner) {
    activeRunner.stop();
    activeRunner = null;
  }
  if (activeLspClient) {
    await activeLspClient.stop();
    activeLspClient = null;
  }
}

module.exports = { activate, deactivate };
