const LOG_LEVELS = { error: 0, warn: 1, info: 2, debug: 3 };

function redactSensitive(text) {
  return String(text)
    .replace(/(Authorization:\s*Bearer\s+)[^\s\r\n]+/gi, "$1[REDACTED]")
    .replace(/(Bearer\s+)[A-Za-z0-9._~+/=-]+/gi, "$1[REDACTED]");
}

class DragonLogger {
  constructor(outputChannel, getLevelFn) {
    this.channel = outputChannel;
    this.getLevel = getLevelFn || (() => "info");
  }

  _shouldLog(level) {
    const cur = LOG_LEVELS[this.getLevel()] ?? LOG_LEVELS.info;
    return (LOG_LEVELS[level] ?? LOG_LEVELS.info) <= cur;
  }

  log(level, msg) {
    if (!this._shouldLog(level)) return;
    const ts = new Date().toISOString();
    this.channel.appendLine(`[${ts}] [${level.toUpperCase()}] ${redactSensitive(msg)}`);
  }

  error(msg) { this.log("error", msg); }
  warn(msg) { this.log("warn", msg); }
  info(msg) { this.log("info", msg); }
  debug(msg) { this.log("debug", msg); }

  show(preserveFocus = true) {
    this.channel.show(preserveFocus);
  }
}

module.exports = { DragonLogger, redactSensitive, LOG_LEVELS };
