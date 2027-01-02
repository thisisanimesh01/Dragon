const fs = require("fs");
const path = require("path");
const cp = require("child_process");

function isExecutableFile(filePath) {
  try {
    const st = fs.statSync(filePath);
    if (!st.isFile()) return false;
    if (process.platform !== "win32") {
      fs.accessSync(filePath, fs.constants.X_OK);
    }
    return true;
  } catch {
    return false;
  }
}

function getCandidatePaths({ configuredPath, workspaceFolders, isTrusted }) {
  const exeName = process.platform === "win32" ? "dragon.exe" : "dragon";
  const candidates = [];

  if (configuredPath && typeof configuredPath === "string" && configuredPath.trim() !== "") {
    const trimmed = configuredPath.trim();
    if (trimmed !== "dragon" && trimmed !== "dragon.exe") {
      candidates.push({ path: trimmed, source: "configured" });
    }
  }

  if (isTrusted && Array.isArray(workspaceFolders)) {
    for (const folder of workspaceFolders) {
      const fsPath = folder && folder.uri ? folder.uri.fsPath : folder;
      if (typeof fsPath === "string" && fsPath.length > 0) {
        candidates.push({ path: path.join(fsPath, "build", exeName), source: "workspace-build" });
        candidates.push({ path: path.join(fsPath, "build-debug", exeName), source: "workspace-build" });
      }
    }
  }

  const pathEnv = process.env.PATH || "";
  for (const dir of pathEnv.split(path.delimiter)) {
    if (dir) {
      candidates.push({ path: path.join(dir, exeName), source: "PATH" });
    }
  }

  if (process.platform === "darwin") {
    candidates.push({ path: "/opt/homebrew/bin/dragon", source: "homebrew" });
    candidates.push({ path: "/usr/local/bin/dragon", source: "usr-local" });
  } else if (process.platform === "linux") {
    candidates.push({ path: "/usr/local/bin/dragon", source: "usr-local" });
    candidates.push({ path: "/usr/bin/dragon", source: "usr-bin" });
  } else if (process.platform === "win32") {
    const localAppData = process.env.LOCALAPPDATA || "";
    const programFiles = process.env.ProgramFiles || "C:\\Program Files";
    if (localAppData) {
      candidates.push({ path: path.join(localAppData, "Dragon", "bin", exeName), source: "localappdata" });
    }
    candidates.push({ path: path.join(programFiles, "Dragon", "bin", exeName), source: "programfiles" });
  }

  return candidates;
}

function probeDragonVersion(exePath, timeoutMs = 3000) {
  return new Promise((resolve) => {
    cp.execFile(exePath, ["--version"], { timeout: timeoutMs, windowsHide: true }, (err, stdout, stderr) => {
      if (err) {
        resolve({ ok: false, error: err.message, version: null });
        return;
      }
      const out = (stdout || stderr || "").trim();
      const m = /dragon\s+([0-9]+\.[0-9]+\.[0-9]+[^\s]*)/i.exec(out);
      resolve({ ok: true, version: m ? m[1] : out, raw: out });
    });
  });
}

async function discoverDragonExecutable(options) {
  const candidates = getCandidatePaths(options);
  const seen = new Set();

  for (const cand of candidates) {
    const resolved = path.resolve(cand.path);
    if (seen.has(resolved)) continue;
    seen.add(resolved);

    if (!isExecutableFile(resolved)) continue;
    const probe = await probeDragonVersion(resolved);
    if (probe.ok) {
      return {
        found: true,
        path: resolved,
        source: cand.source,
        version: probe.version,
        rawVersion: probe.raw
      };
    }
  }

  return {
    found: false,
    path: null,
    source: null,
    version: null,
    error: "No valid 'dragon' executable found. Configure 'dragon.executablePath' or add 'dragon' to PATH."
  };
}

module.exports = {
  isExecutableFile,
  getCandidatePaths,
  probeDragonVersion,
  discoverDragonExecutable
};
