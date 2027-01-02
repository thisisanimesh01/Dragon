const fs = require("fs");
const os = require("os");
const path = require("path");

async function run() {
  const logFile = process.env.DRAGON_EXT_TEST_LOG || path.join(os.tmpdir(), "dragon_ext_host_test.log");
  try {
    const tests = require("./extension.test");
    await tests.runSuite();
    fs.writeFileSync(logFile, "PASS\n", "utf8");
    console.log("[vscode-ext-host] All extension-host integration tests passed.");
  } catch (err) {
    fs.writeFileSync(logFile, "FAIL: " + (err && err.stack ? err.stack : String(err)) + "\n", "utf8");
    throw err;
  }
}

module.exports = { run };
