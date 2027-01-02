#include "ast.h"
#include "bytecode.h"
#include "compiler.h"
#include "devtools.h"
#include "diagnostic.h"
#include "interpreter.h"
#include "lexer.h"
#include "lsp.h"
#include "parser.h"
#include "pkg_manager.h"
#include "semantic.h"
#include "vm.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr const char* DRAGON_VERSION = "0.4.0";
constexpr size_t MAX_SOURCE_BYTES = 16ULL * 1024ULL * 1024ULL; // 16 MiB

void printHelp() {
    std::cout << "Dragon Programming Language Interpreter & Toolchain v" << DRAGON_VERSION << "\n\n"
              << "Usage:\n"
              << "  dragon [options] <file.drn>\n"
              << "  dragon [--repl] [options]\n"
              << "  dragon <subcommand> [args]\n\n"
              << "Subcommands:\n"
              << "  init [name]            Initialize a new Dragon project (dragon.toml)\n"
              << "  run [--engine=vm]      Run project entry point\n"
              << "  test                   Run project tests/*.drn\n"
              << "  add <name> <path>      Add local path dependency\n"
              << "  remove <name>          Remove dependency\n"
              << "  install                Resolve dependencies and update dragon.lock\n"
              << "  list                   List resolved dependencies\n"
              << "  build                  Compile project entry to build/<name>.drnc\n"
              << "  fmt [--check] <file>   Format Dragon source file\n"
              << "  lint <file>            Run static linter on Dragon source file\n"
              << "  debug <file>           Start interactive source-level debugger\n"
              << "  lsp                    Start Language Server Protocol (stdio JSON-RPC)\n\n"
              << "Options:\n"
              << "  -h, --help             Show this help message and exit\n"
              << "  -v, --version          Show version information and exit\n"
              << "      --repl             Start interactive REPL\n"
              << "      --check <file>     Lex, parse, and semantically check <file>\n"
              << "      --dump-tokens <f>  Print token stream for <f>\n"
              << "      --dump-ast <f>     Print AST for <f>\n"
              << "      --dump-bytecode <f> Disassemble compiled bytecode for <f>\n"
              << "      --engine=tree|vm   Select execution engine (default: tree)\n"
              << "      -O0                Disable bytecode optimizations (default)\n"
              << "      -O1                Enable safe baseline bytecode optimizations\n"
              << "      --opt-stats        Print compiler optimization statistics to stderr\n"
              << "      --profile          Run VM with profiler summary\n"
              << "      --profile-json <f> Write profiler JSON report to <f>\n"
              << "      --gc-stats         Print GC statistics after VM execution\n"
              << "      --max-depth <n>    Set max parser & call depth (1..1024, default: 256)\n"
              << "      --max-steps <n>    Set execution step budget (default: 10000000, 0 = unlimited)\n"
              << "      --sandbox-root <d> Restrict module imports and fs access to <d>\n"
              << "      --module-path <d>  Add module search directory\n"
              << "      --allow-net        Allow std/net TCP networking (deny by default)\n"
              << "      --allow-net-host <h> Allow std/net access only to host <h> (repeatable)\n"
              << "      --allow-http       Allow std/http client requests (deny by default)\n"
              << "      --allow-http-host <h> Allow std/http access only to host <h> (repeatable)\n"
              << "      --allow-env        Allow std/system environment variable access (deny by default)\n"
              << "      --allow-process    Allow std/process child-process execution (deny by default)\n"
              << "      --allow-exec <exe> Allow std/process only for executable <exe> (repeatable)\n"
              << "      --read-only-fs     Deny filesystem write/modify/remove operations\n"
              << "      --deny-fs          Deny all std/fs filesystem operations\n"
              << "      --max-workers <n>  Set std/task worker pool size (1..8, default: 4)\n";
}

bool readFileChecked(const std::string& path, std::string& outContent, std::string& outErr) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        outErr = "Could not open file: " + path;
        return false;
    }
    std::streamsize size = file.tellg();
    if (size < 0) {
        outErr = "Could not determine size of file: " + path;
        return false;
    }
    if (static_cast<size_t>(size) > MAX_SOURCE_BYTES) {
        outErr = "File exceeds maximum supported size of 16 MiB: " + path;
        return false;
    }
    file.seekg(0, std::ios::beg);
    outContent.resize(static_cast<size_t>(size));
    if (size > 0 && !file.read(&outContent[0], size)) {
        outErr = "Failed to read file: " + path;
        return false;
    }
    return true;
}

bool hasUnclosedDelimiters(const std::string& source) {
    int braceDepth = 0;
    int parenDepth = 0;
    int bracketDepth = 0;
    bool inString = false;
    bool escaped = false;
    bool inComment = false;

    for (size_t i = 0; i < source.size(); ++i) {
        char c = source[i];
        if (inComment) {
            if (c == '\n') inComment = false;
            continue;
        }
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                inString = false;
            }
            continue;
        }
        if (c == '#') {
            inComment = true;
            continue;
        }
        if (c == '/' && i + 1 < source.size() && source[i + 1] == '/') {
            inComment = true;
            i++;
            continue;
        }
        if (c == '"') {
            inString = true;
            continue;
        }
        switch (c) {
            case '{': braceDepth++; break;
            case '}': braceDepth--; break;
            case '(': parenDepth++; break;
            case ')': parenDepth--; break;
            case '[': bracketDepth++; break;
            case ']': bracketDepth--; break;
            default: break;
        }
    }

    return braceDepth > 0 || parenDepth > 0 || bracketDepth > 0;
}

int runSource(const std::string& source,
              const std::string& filename,
              size_t maxParserDepth,
              dragon::RuntimeConfig runtimeConfig,
              bool checkOnly,
              bool dumpTokens,
              bool dumpAstFlag,
              bool dumpBytecodeFlag,
              bool useVm,
              bool printGcStats,
              dragon::OptimizationLevel optLevel = dragon::OptimizationLevel::O0,
              bool printOptStats = false) {
    try {
        auto tokens = dragon::tokenize(source, filename);
        if (dumpTokens) {
            std::cout << dragon::formatTokens(tokens);
            return 0;
        }

        auto program = dragon::parse(tokens, maxParserDepth);
        dragon::SemanticAnalyzer semantic;
        semantic.analyze(program);

        if (dumpAstFlag) {
            std::cout << dragon::dumpAst(program);
            return 0;
        }
        if (dumpBytecodeFlag) {
            dragon::BytecodeCompiler compiler(optLevel);
            auto mod = compiler.compile(program, filename);
            if (printOptStats) {
                std::cerr << dragon::formatOptimizationStats(compiler.stats(), optLevel);
            }
            std::cout << dragon::disassembleModule(mod);
            return 0;
        }
        if (checkOnly) {
            return 0;
        }

        if (useVm) {
            dragon::BytecodeCompiler compiler(optLevel);
            auto mod = compiler.compile(program, filename);
            if (printOptStats) {
                std::cerr << dragon::formatOptimizationStats(compiler.stats(), optLevel);
            }
            dragon::DragonVM vm(runtimeConfig);
            vm.setOptimizationLevel(optLevel);
            vm.execute(mod);
            if (printGcStats) {
                auto st = vm.gcStats();
                std::cerr << "[GC] live=" << st.liveObjects
                          << " bytes=" << st.bytesAllocated
                          << " peak_bytes=" << st.peakBytesAllocated
                          << " allocs=" << st.totalAllocations
                          << " collections=" << st.totalCollections
                          << " reclaimed=" << st.totalReclaimedObjects
                          << " steps=" << vm.stepsExecuted()
                          << " calls=" << vm.callsExecuted()
                          << " peak_stack=" << vm.peakStackSize()
                          << " max_depth=" << vm.maxCallDepthSeen() << "\n";
            }
            return 0;
        }

        dragon::Interpreter interpreter(runtimeConfig);
        interpreter.execute(program, false);
        return 0;
    } catch (const dragon::ParseErrorCollection& errs) {
        for (const auto& e : errs.errors()) {
            std::cerr << dragon::formatDiagnostic(e, source) << "\n";
        }
        return dragon::exitCodeFor(dragon::ErrorCategory::Syntax);
    } catch (const dragon::SemanticErrorCollection& errs) {
        for (const auto& e : errs.errors()) {
            std::cerr << dragon::formatDiagnostic(e, source) << "\n";
        }
        return dragon::exitCodeFor(dragon::ErrorCategory::Semantic);
    } catch (const dragon::DragonError& err) {
        std::cerr << dragon::formatDiagnostic(err, source) << "\n";
        return dragon::exitCodeFor(err.category());
    } catch (const std::exception& err) {
        std::cerr << "Internal error: " << err.what() << "\n";
        return 1;
    }
}

int runRepl(size_t maxParserDepth, dragon::RuntimeConfig runtimeConfig) {
    std::cout << "Dragon v" << DRAGON_VERSION << " REPL (type :help for commands, :quit or Ctrl+D to exit)\n";
    dragon::Interpreter interpreter(runtimeConfig);
    std::string buffer;

    while (true) {
        std::cout << (buffer.empty() ? "dragon> " : "...     ") << std::flush;
        std::string line;
        if (!std::getline(std::cin, line)) {
            if (!buffer.empty()) {
                std::cerr << "\nSyntax error: unexpected EOF in multiline input\n";
            } else {
                std::cout << "\n";
            }
            break;
        }

        if (buffer.empty()) {
            if (line == ":quit" || line == ":exit") {
                break;
            }
            if (line == ":help") {
                std::cout << "REPL commands:\n"
                          << "  :help    Show this help\n"
                          << "  :quit    Exit the REPL\n"
                          << "  :exit    Exit the REPL\n";
                continue;
            }
        }

        buffer += line + "\n";
        if (hasUnclosedDelimiters(buffer)) {
            continue;
        }

        std::string input = std::move(buffer);
        buffer.clear();

        if (input.find_first_not_of(" \t\r\n") == std::string::npos) {
            continue;
        }

        try {
            auto tokens = dragon::tokenize(input, "<repl>");
            auto program = dragon::parse(tokens, maxParserDepth);
            dragon::SemanticAnalyzer semantic;
            semantic.analyze(program);

            interpreter.resetSteps();
            if (program.statements.size() == 1) {
                if (auto* exprStmt = dynamic_cast<const dragon::ExprStmt*>(program.statements[0].get())) {
                    dragon::Value val = interpreter.evaluateExpression(exprStmt->expr.get());
                    if (!val.isNull()) {
                        std::cout << val.toString() << "\n";
                    }
                    continue;
                }
            }
            interpreter.execute(program, true);
        } catch (const dragon::ParseErrorCollection& errs) {
            for (const auto& e : errs.errors()) {
                std::cerr << dragon::formatDiagnostic(e, input) << "\n";
            }
        } catch (const dragon::SemanticErrorCollection& errs) {
            for (const auto& e : errs.errors()) {
                std::cerr << dragon::formatDiagnostic(e, input) << "\n";
            }
        } catch (const dragon::DragonError& err) {
            std::cerr << dragon::formatDiagnostic(err, input) << "\n";
        } catch (const std::exception& err) {
            std::cerr << "Internal error: " << err.what() << "\n";
        }
    }
    return 0;
}

bool parseSizeArg(const std::string& val, size_t& out) {
    if (val.empty()) return false;
    try {
        size_t idx = 0;
        unsigned long long parsed = std::stoull(val, &idx, 10);
        if (idx != val.size()) return false;
        out = static_cast<size_t>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc >= 2) {
        std::string sub = argv[1];
        if (sub == "init") {
            return dragon::PackageManager::initProject(".", argc >= 3 ? argv[2] : "");
        }
        if (sub == "add") {
            if (argc < 4) { std::cerr << "Usage: dragon add <name> <path>\n"; return 1; }
            return dragon::PackageManager::addDependency(".", argv[2], argv[3]);
        }
        if (sub == "remove") {
            if (argc < 3) { std::cerr << "Usage: dragon remove <name>\n"; return 1; }
            return dragon::PackageManager::removeDependency(".", argv[2]);
        }
        if (sub == "install") return dragon::PackageManager::installDependencies(".");
        if (sub == "list") return dragon::PackageManager::listDependencies(".");
        if (sub == "run") {
            bool vm = (argc >= 3 && std::string(argv[2]) == "--engine=vm");
            return dragon::PackageManager::runProject(".", vm);
        }
        if (sub == "test") return dragon::PackageManager::testProject(".");
        if (sub == "build") return dragon::PackageManager::buildProject(".");
        if (sub == "lsp") {
            dragon::DragonLspServer lsp;
            return lsp.run();
        }
        if (sub == "fmt") {
            bool checkOnly = false;
            bool useStdin = false;
            std::string file;
            for (int i = 2; i < argc; ++i) {
                std::string a = argv[i];
                if (a == "--check") checkOnly = true;
                else if (a == "--stdin") useStdin = true;
                else file = a;
            }
            if (useStdin) {
                std::ostringstream ss;
                ss << std::cin.rdbuf();
                std::cout << dragon::formatDragonSource(ss.str());
                return 0;
            }
            if (file.empty()) { std::cerr << "Usage: dragon fmt [--check|--stdin] <file.drn>\n"; return 1; }
            std::string src, ioErr;
            if (!readFileChecked(file, src, ioErr)) { std::cerr << ioErr << "\n"; return 1; }
            std::string formatted = dragon::formatDragonSource(src);
            if (checkOnly) {
                if (formatted != src) {
                    std::cerr << file << ": needs formatting\n";
                    return 1;
                }
                return 0;
            }
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << formatted;
            return 0;
        }
        if (sub == "lint") {
            if (argc < 3) { std::cerr << "Usage: dragon lint <file.drn>\n"; return 1; }
            std::string src, ioErr;
            if (!readFileChecked(argv[2], src, ioErr)) { std::cerr << ioErr << "\n"; return 1; }
            try {
                auto warnings = dragon::lintDragonSource(src, argv[2]);
                std::cout << dragon::formatLintWarnings(warnings);
                return 0;
            } catch (const std::exception& e) {
                std::cerr << e.what() << "\n";
                return 3;
            }
        }
        if (sub == "debug") {
            if (argc < 3) { std::cerr << "Usage: dragon debug <file.drn>\n"; return 1; }
            std::string src, ioErr;
            if (!readFileChecked(argv[2], src, ioErr)) { std::cerr << ioErr << "\n"; return 1; }
            return dragon::runCliDebugger(src, argv[2]);
        }
    }

    bool replMode = false;
    bool checkOnly = false;
    bool dumpTokens = false;
    bool dumpAstFlag = false;
    bool dumpBytecodeFlag = false;
    bool useVm = false;
    bool printGcStats = false;
    bool printOptStats = false;
    dragon::OptimizationLevel optLevel = dragon::OptimizationLevel::O0;
    bool profileFlag = false;
    std::string profileJsonPath;
    size_t maxDepth = 256;
    dragon::RuntimeConfig runtimeConfig;
    std::string targetFile;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printHelp();
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "dragon " << DRAGON_VERSION << "\n";
            return 0;
        }
        if (arg == "--repl") {
            replMode = true;
            continue;
        }
        if (arg == "--check") {
            checkOnly = true;
            continue;
        }
        if (arg == "--dump-tokens") {
            dumpTokens = true;
            continue;
        }
        if (arg == "--dump-ast") {
            dumpAstFlag = true;
            continue;
        }
        if (arg == "--dump-bytecode") {
            dumpBytecodeFlag = true;
            continue;
        }
        if (arg == "--engine=vm") {
            useVm = true;
            continue;
        }
        if (arg == "--engine=tree") {
            useVm = false;
            continue;
        }
        if (arg == "-O0") {
            optLevel = dragon::OptimizationLevel::O0;
            continue;
        }
        if (arg == "-O1") {
            optLevel = dragon::OptimizationLevel::O1;
            continue;
        }
        if (arg == "--opt-stats") {
            printOptStats = true;
            continue;
        }
        if (arg == "--gc-stats") {
            printGcStats = true;
            continue;
        }
        if (arg == "--profile") {
            profileFlag = true;
            continue;
        }
        if (arg == "--profile-json") {
            if (i + 1 >= argc) {
                std::cerr << "Expected file path after --profile-json\n";
                return 1;
            }
            profileFlag = true;
            profileJsonPath = argv[++i];
            continue;
        }
        if (arg == "--max-depth") {
            if (i + 1 >= argc || !parseSizeArg(argv[++i], maxDepth) || maxDepth == 0 || maxDepth > 1024) {
                std::cerr << "Invalid value for --max-depth (must be integer in 1..1024)\n";
                return 1;
            }
            runtimeConfig.maxCallDepth = maxDepth;
            continue;
        }
        if (arg == "--max-steps") {
            if (i + 1 >= argc || !parseSizeArg(argv[++i], runtimeConfig.maxSteps)) {
                std::cerr << "Invalid value for --max-steps (must be non-negative integer)\n";
                return 1;
            }
            continue;
        }
        if (arg == "--sandbox-root") {
            if (i + 1 >= argc) {
                std::cerr << "Expected directory after --sandbox-root\n";
                return 1;
            }
            runtimeConfig.sandboxRoot = argv[++i];
            continue;
        }
        if (arg == "--module-path") {
            if (i + 1 >= argc) {
                std::cerr << "Expected directory after --module-path\n";
                return 1;
            }
            runtimeConfig.modulePaths.push_back(argv[++i]);
            continue;
        }
        if (arg == "--allow-net") {
            runtimeConfig.permissions.allowNet = true;
            continue;
        }
        if (arg == "--allow-net-host") {
            if (i + 1 >= argc) {
                std::cerr << "Expected host after --allow-net-host\n";
                return 1;
            }
            runtimeConfig.permissions.allowNet = true;
            runtimeConfig.permissions.netAllowHosts.push_back(argv[++i]);
            continue;
        }
        if (arg == "--allow-http") {
            runtimeConfig.permissions.allowHttp = true;
            continue;
        }
        if (arg == "--allow-http-host") {
            if (i + 1 >= argc) {
                std::cerr << "Expected host after --allow-http-host\n";
                return 1;
            }
            runtimeConfig.permissions.allowHttp = true;
            runtimeConfig.permissions.httpAllowHosts.push_back(argv[++i]);
            continue;
        }
        if (arg == "--allow-env") {
            runtimeConfig.permissions.allowEnv = true;
            continue;
        }
        if (arg == "--allow-process") {
            runtimeConfig.permissions.allowProcess = true;
            continue;
        }
        if (arg == "--allow-exec") {
            if (i + 1 >= argc) {
                std::cerr << "Expected executable path after --allow-exec\n";
                return 1;
            }
            runtimeConfig.permissions.allowProcess = true;
            runtimeConfig.permissions.processAllowlist.push_back(argv[++i]);
            continue;
        }
        if (arg == "--read-only-fs") {
            runtimeConfig.permissions.allowFsWrite = false;
            continue;
        }
        if (arg == "--deny-fs") {
            runtimeConfig.permissions.allowFsRead = false;
            runtimeConfig.permissions.allowFsWrite = false;
            continue;
        }
        if (arg == "--max-workers") {
            size_t mw = 0;
            if (i + 1 >= argc || !parseSizeArg(argv[++i], mw) || mw == 0 || mw > 8) {
                std::cerr << "Invalid value for --max-workers (must be integer in 1..8)\n";
                return 1;
            }
            runtimeConfig.maxWorkers = mw;
            continue;
        }
        if (!arg.empty() && arg[0] == '-') {
            std::cerr << "Unknown option: " << arg << "\n";
            std::cerr << "Run 'dragon --help' for usage.\n";
            return 1;
        }
        if (!targetFile.empty()) {
            std::cerr << "Unexpected extra argument: " << arg << "\n";
            return 1;
        }
        targetFile = arg;
    }

    if (replMode || (targetFile.empty() && !checkOnly && !dumpTokens && !dumpAstFlag)) {
        if (!targetFile.empty()) {
            std::cerr << "Cannot combine --repl with a script file\n";
            return 1;
        }
        return runRepl(maxDepth, runtimeConfig);
    }

    if (targetFile.empty()) {
        std::cerr << "Expected a <file.drn> argument\n";
        return 1;
    }

    std::string source;
    std::string ioErr;
    if (!readFileChecked(targetFile, source, ioErr)) {
        std::cerr << ioErr << "\n";
        return 1;
    }

    if (targetFile.size() >= 5 && targetFile.compare(targetFile.size() - 5, 5, ".drnc") == 0) {
        try {
            std::vector<uint8_t> bytes(source.begin(), source.end());
            auto mod = dragon::deserializeBytecode(bytes, targetFile);
            dragon::DragonVM vm(runtimeConfig);
            vm.execute(mod);
            if (printGcStats) {
                auto st = vm.gcStats();
                std::cerr << "[GC] live=" << st.liveObjects
                          << " bytes=" << st.bytesAllocated
                          << " peak_bytes=" << st.peakBytesAllocated
                          << " allocs=" << st.totalAllocations
                          << " collections=" << st.totalCollections
                          << " reclaimed=" << st.totalReclaimedObjects
                          << " steps=" << vm.stepsExecuted()
                          << " calls=" << vm.callsExecuted()
                          << " peak_stack=" << vm.peakStackSize()
                          << " max_depth=" << vm.maxCallDepthSeen() << "\n";
            }
            return 0;
        } catch (const dragon::DragonError& err) {
            std::cerr << dragon::formatDiagnostic(err, "") << "\n";
            return dragon::exitCodeFor(err.category());
        }
    }

    if (profileFlag) {
        try {
            auto report = dragon::runVmProfiled(source, targetFile, runtimeConfig);
            std::cerr << dragon::formatProfileText(report);
            if (!profileJsonPath.empty()) {
                std::ofstream out(profileJsonPath, std::ios::trunc);
                out << dragon::formatProfileJson(report);
            }
            return 0;
        } catch (const std::exception& e) {
            std::cerr << e.what() << "\n";
            return 5;
        }
    }

    return runSource(source, targetFile, maxDepth, runtimeConfig, checkOnly, dumpTokens,
                     dumpAstFlag, dumpBytecodeFlag, useVm, printGcStats, optLevel, printOptStats);
}
