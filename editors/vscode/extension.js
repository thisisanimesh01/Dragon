const vscode = require("vscode");
const cp = require("child_process");

function getDragonPath() {
  return vscode.workspace.getConfiguration("dragon").get("executablePath", "dragon");
}

function runInTerminal(args) {
  const editor = vscode.window.activeTextEditor;
  if (!editor) return;
  const term = vscode.window.activeTerminal || vscode.window.createTerminal("Dragon");
  term.show(true);
  term.sendText(`"${getDragonPath()}" ${args} "${editor.document.fileName}"`);
}

function activate(context) {
  context.subscriptions.push(
    vscode.commands.registerCommand("dragon.runFile", () => runInTerminal("--engine=tree")),
    vscode.commands.registerCommand("dragon.runFileVm", () => runInTerminal("--engine=vm")),
    vscode.commands.registerCommand("dragon.formatFile", () => {
      const editor = vscode.window.activeTextEditor;
      if (!editor) return;
      cp.execFile(getDragonPath(), ["fmt", editor.document.fileName], (err, _out, stderr) => {
        if (err) vscode.window.showErrorMessage(`Dragon fmt failed: ${stderr || err.message}`);
      });
    }),
    vscode.commands.registerCommand("dragon.lintFile", () => {
      const editor = vscode.window.activeTextEditor;
      if (!editor) return;
      cp.execFile(getDragonPath(), ["lint", editor.document.fileName], (_err, stdout, stderr) => {
        const msg = (stdout || stderr || "No lint warnings.").trim();
        vscode.window.showInformationMessage(msg);
      });
    })
  );
}

function deactivate() {}

module.exports = { activate, deactivate };
