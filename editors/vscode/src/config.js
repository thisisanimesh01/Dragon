const VALID_ENGINES = new Set(["tree", "vm"]);
const VALID_OPT_LEVELS = new Set(["-O0", "-O1"]);
const DENIED_UNTRUSTED_FLAGS = new Set([
  "--allow-net",
  "--allow-net-host",
  "--allow-http",
  "--allow-http-host",
  "--allow-env",
  "--allow-process",
  "--allow-exec"
]);

function getDragonConfig(vscodeApi) {
  const cfg = vscodeApi.workspace.getConfiguration("dragon");
  const isTrusted = vscodeApi.workspace.isTrusted;

  const rawEngine = cfg.get("execution.defaultEngine", "tree");
  const defaultEngine = VALID_ENGINES.has(rawEngine) ? rawEngine : "tree";

  const rawOpt = cfg.get("execution.optimizationLevel", "-O0");
  const optimizationLevel = VALID_OPT_LEVELS.has(rawOpt) ? rawOpt : "-O0";

  const rawArgs = cfg.get("execution.runtimeArgs", []);
  const runtimeArgs = validateRuntimeArgs(rawArgs, isTrusted);

  return {
    executablePath: isTrusted ? cfg.get("executablePath", "") : "",
    defaultEngine,
    optimizationLevel,
    runtimeArgs,
    lspEnabled: cfg.get("lsp.enable", true),
    diagnosticsEnabled: cfg.get("diagnostics.enable", true),
    formatOnSave: cfg.get("formatting.onSave", false),
    logLevel: cfg.get("logging.level", "info"),
    isTrusted
  };
}

function validateRuntimeArgs(args, isTrusted) {
  if (!Array.isArray(args)) return [];
  const safe = [];
  for (const item of args) {
    if (typeof item !== "string" || item.length === 0) continue;
    // Reject shell metacharacters or newlines
    if (/[\r\n\0]/.test(item)) continue;
    if (!isTrusted) {
      // Untrusted workspaces cannot pass arbitrary runtime arguments
      continue;
    }
    const flagName = item.split("=")[0];
    if (DENIED_UNTRUSTED_FLAGS.has(flagName)) {
      // Extension must never silently grant sensitive permissions via saved workspace config
      continue;
    }
    safe.push(item);
  }
  return safe;
}

module.exports = {
  getDragonConfig,
  validateRuntimeArgs,
  VALID_ENGINES,
  VALID_OPT_LEVELS,
  DENIED_UNTRUSTED_FLAGS
};
