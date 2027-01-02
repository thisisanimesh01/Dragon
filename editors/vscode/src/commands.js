function registerCommands(context, deps) {
  const { vscode, logger, getConfig, resolveExe, lspClient, runner } = deps;

  const ensureTrustedAndExe = async (actionName) => {
    if (!vscode.workspace.isTrusted) {
      vscode.window.showWarningMessage(`Dragon: '${actionName}' is disabled in untrusted workspaces.`);
      return null;
    }
    const exe = await resolveExe();
    if (!exe.found) {
      const pick = await vscode.window.showErrorMessage(exe.error, "Configure Executable");
      if (pick === "Configure Executable") {
        await vscode.commands.executeCommand("dragon.configureExecutable");
      }
      return null;
    }
    return exe;
  };

  const runWithOptions = async (overrideEngine, overrideOpt) => {
    const exe = await ensureTrustedAndExe("Run File");
    if (!exe) return;
    const editor = vscode.window.activeTextEditor;
    if (!editor) {
      vscode.window.showInformationMessage("Open a Dragon (.drn) file to run.");
      return;
    }
    if (editor.document.isDirty) {
      await editor.document.save();
    }
    const cfg = getConfig();
    const engine = overrideEngine || cfg.defaultEngine;
    const opt = overrideOpt || cfg.optimizationLevel;
    runner.runFile(exe.path, editor.document.fileName, engine, opt, cfg.runtimeArgs);
  };

  context.subscriptions.push(
    vscode.commands.registerCommand("dragon.runFile", () => runWithOptions(null, null)),
    vscode.commands.registerCommand("dragon.runFileTree", () => runWithOptions("tree", "-O0")),
    vscode.commands.registerCommand("dragon.runFileVm", () => runWithOptions("vm", "-O0")),
    vscode.commands.registerCommand("dragon.runFileVmO1", () => runWithOptions("vm", "-O1")),
    vscode.commands.registerCommand("dragon.stopRun", () => {
      if (!runner.stop()) {
        vscode.window.showInformationMessage("No Dragon program is currently running.");
      }
    }),
    vscode.commands.registerCommand("dragon.restartLanguageServer", async () => {
      const ok = await lspClient.restart();
      if (ok) {
        vscode.window.showInformationMessage("Dragon Language Server restarted.");
      }
    }),
    vscode.commands.registerCommand("dragon.formatFile", async () => {
      await vscode.commands.executeCommand("editor.action.formatDocument");
    }),
    vscode.commands.registerCommand("dragon.lintFile", async () => {
      const exe = await ensureTrustedAndExe("Lint File");
      if (!exe) return;
      const editor = vscode.window.activeTextEditor;
      if (!editor) return;
      const res = await runner.lintFile(exe.path, editor.document.fileName);
      logger.info(`[lint] ${res.output}`);
      vscode.window.showInformationMessage(res.output);
    }),
    vscode.commands.registerCommand("dragon.checkInstallation", async () => {
      const exe = await resolveExe();
      if (exe.found) {
        const msg = `Dragon ${exe.version || ""} found at ${exe.path} (source: ${exe.source})`;
        logger.info(msg);
        vscode.window.showInformationMessage(msg);
      } else {
        logger.warn(exe.error);
        vscode.window.showWarningMessage(exe.error);
      }
    }),
    vscode.commands.registerCommand("dragon.showVersion", async () => {
      const exe = await resolveExe();
      if (!exe.found) {
        vscode.window.showWarningMessage(exe.error);
        return;
      }
      vscode.window.showInformationMessage(exe.rawVersion || `dragon ${exe.version}`);
    }),
    vscode.commands.registerCommand("dragon.configureExecutable", async () => {
      const current = vscode.workspace.getConfiguration("dragon").get("executablePath", "");
      const value = await vscode.window.showInputBox({
        title: "Configure Dragon Executable Path",
        prompt: "Enter the path to the dragon executable (leave blank for automatic discovery)",
        value: current
      });
      if (value === undefined) return;
      await vscode.workspace.getConfiguration("dragon").update(
        "executablePath",
        value.trim(),
        vscode.ConfigurationTarget.Global
      );
      await lspClient.restart();
    }),
    vscode.commands.registerCommand("dragon.showOutput", () => {
      logger.show(false);
    })
  );
}

module.exports = { registerCommands };
