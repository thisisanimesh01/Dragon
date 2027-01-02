const cp = require("child_process");
const path = require("path");

class DragonRunner {
  constructor(vscodeApi, logger, runChannel) {
    this.vscode = vscodeApi;
    this.logger = logger;
    this.runChannel = runChannel;
    this.activeProc = null;
  }

  isRunning() {
    return !!(this.activeProc && !this.activeProc.killed);
  }

  stop() {
    if (!this.activeProc) return false;
    const proc = this.activeProc;
    this.activeProc = null;
    try {
      proc.kill("SIGTERM");
      setTimeout(() => {
        try {
          if (!proc.killed) proc.kill("SIGKILL");
        } catch {}
      }, 1000);
      this.runChannel.appendLine("\n[Dragon] Execution stopped by user.");
      return true;
    } catch {
      return false;
    }
  }

  runFile(exePath, filePath, engine, optLevel, runtimeArgs) {
    if (this.activeProc) {
      this.stop();
    }
    const args = [`--engine=${engine}`];
    if (engine === "vm" && optLevel) {
      args.push(optLevel);
    }
    if (Array.isArray(runtimeArgs) && runtimeArgs.length > 0) {
      args.push(...runtimeArgs);
    }
    args.push(filePath);

    this.runChannel.clear();
    this.runChannel.show(true);
    this.runChannel.appendLine(`[Dragon] Running: ${path.basename(filePath)} (${args.slice(0, -1).join(" ")})`);

    const proc = cp.spawn(exePath, args, {
      cwd: path.dirname(filePath),
      shell: false,
      windowsHide: true
    });
    this.activeProc = proc;

    proc.stdout.on("data", (d) => this.runChannel.append(d.toString("utf8")));
    proc.stderr.on("data", (d) => this.runChannel.append(d.toString("utf8")));
    proc.on("error", (err) => {
      if (this.activeProc === proc) this.activeProc = null;
      this.runChannel.appendLine(`\n[Dragon] Launch error: ${err.message}`);
    });
    proc.on("close", (code, signal) => {
      if (this.activeProc === proc) this.activeProc = null;
      this.runChannel.appendLine(`\n[Dragon] Exited with code ${code}${signal ? ` (signal ${signal})` : ""}.`);
    });
    return proc;
  }

  formatText(exePath, text) {
    return new Promise((resolve) => {
      const proc = cp.spawn(exePath, ["fmt", "--stdin"], {
        shell: false,
        windowsHide: true
      });
      let stdout = "";
      let stderr = "";
      proc.stdout.on("data", (d) => { stdout += d.toString("utf8"); });
      proc.stderr.on("data", (d) => { stderr += d.toString("utf8"); });
      proc.on("close", (code) => {
        if (code !== 0 || !stdout) {
          if (stderr) this.logger.warn(`Format error: ${stderr.trim()}`);
          resolve(null);
          return;
        }
        resolve(stdout);
      });
      proc.on("error", (err) => {
        this.logger.warn(`Format launch error: ${err.message}`);
        resolve(null);
      });
      proc.stdin.end(text);
    });
  }

  lintFile(exePath, filePath) {
    return new Promise((resolve) => {
      cp.execFile(exePath, ["lint", filePath], { timeout: 5000, windowsHide: true }, (err, stdout, stderr) => {
        const output = (stdout || stderr || "").trim();
        resolve({ exitCode: err ? (err.code || 1) : 0, output: output || "No lint warnings." });
      });
    });
  }
}

module.exports = { DragonRunner };
