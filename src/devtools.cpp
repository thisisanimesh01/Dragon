#include "devtools.h"

#include "compiler.h"
#include "lexer.h"
#include "parser.h"
#include "semantic.h"
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <unordered_set>

namespace dragon {

// ==================== FORMATTER ====================

std::string formatDragonSource(const std::string& source) {
    // Line-based canonical formatter preserving comments and blank lines,
    // normalizing indentation (4 spaces per '{' / '}') and trailing whitespace.
    std::istringstream in(source);
    std::ostringstream out;
    std::string line;
    int indentLevel = 0;
    bool prevBlank = false;

    auto trimEnd = [](std::string& s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
            s.pop_back();
        }
    };

    auto countBracesOutsideStrings = [](const std::string& s, int& openCount, int& closeCount, int& leadingClose) {
        openCount = 0;
        closeCount = 0;
        leadingClose = 0;
        bool inStr = false;
        bool esc = false;
        bool seenNonClose = false;
        for (size_t i = 0; i < s.size(); ++i) {
            char c = s[i];
            if (inStr) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') inStr = false;
                continue;
            }
            if (c == '#') break;
            if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') break;
            if (c == '"') {
                inStr = true;
                seenNonClose = true;
                continue;
            }
            if (c == '{') {
                openCount++;
                seenNonClose = true;
            } else if (c == '}') {
                closeCount++;
                if (!seenNonClose) leadingClose++;
            } else if (c != ' ' && c != '\t') {
                seenNonClose = true;
            }
        }
    };

    while (std::getline(in, line)) {
        trimEnd(line);
        size_t firstNonWs = line.find_first_not_of(" \t");
        if (firstNonWs == std::string::npos) {
            if (!prevBlank) {
                out << "\n";
                prevBlank = true;
            }
            continue;
        }
        prevBlank = false;
        std::string trimmed = line.substr(firstNonWs);

        int openCount = 0, closeCount = 0, leadingClose = 0;
        countBracesOutsideStrings(trimmed, openCount, closeCount, leadingClose);

        int thisIndent = std::max(0, indentLevel - leadingClose);
        for (int i = 0; i < thisIndent; ++i) out << "    ";
        out << trimmed << "\n";

        indentLevel = std::max(0, indentLevel + openCount - closeCount);
    }

    std::string result = out.str();
    while (result.size() >= 2 && result[result.size() - 1] == '\n' && result[result.size() - 2] == '\n') {
        result.pop_back();
    }
    if (!result.empty() && result.back() != '\n') {
        result.push_back('\n');
    }
    return result;
}

// ==================== LINTER ====================

namespace {

class LinterVisitor {
public:
    std::vector<LintWarning> warnings;

    void lint(const Program& prog) {
        scopes_.emplace_back();
        lintStatements(prog.statements);
        checkUnusedInTopScope();
        scopes_.pop_back();
    }

private:
    struct DeclInfo {
        SourceSpan span;
        bool used = false;
    };
    std::vector<std::unordered_map<std::string, DeclInfo>> scopes_;

    void declare(const std::string& name, const SourceSpan& span) {
        for (int i = static_cast<int>(scopes_.size()) - 2; i >= 0; --i) {
            if (scopes_[static_cast<size_t>(i)].count(name)) {
                warnings.push_back(LintWarning{span, "shadowing",
                    "Declaration '" + name + "' shadows an outer variable"});
                break;
            }
        }
        scopes_.back()[name] = DeclInfo{span, false};
    }

    void markUsed(const std::string& name) {
        for (int i = static_cast<int>(scopes_.size()) - 1; i >= 0; --i) {
            auto it = scopes_[static_cast<size_t>(i)].find(name);
            if (it != scopes_[static_cast<size_t>(i)].end()) {
                it->second.used = true;
                return;
            }
        }
    }

    void checkUnusedInTopScope() {
        for (const auto& kv : scopes_.back()) {
            if (!kv.second.used && !kv.first.empty() && kv.first[0] != '_') {
                warnings.push_back(LintWarning{kv.second.span, "unused-var",
                    "Unused declaration '" + kv.first + "'"});
            }
        }
    }

    void lintStatements(const std::vector<StmtPtr>& stmts) {
        bool terminated = false;
        for (const auto& s : stmts) {
            if (terminated) {
                warnings.push_back(LintWarning{s->span, "unreachable-code",
                    "Unreachable statement after control-flow exit"});
                terminated = false;
            }
            lintStmt(s.get());
            if (dynamic_cast<const ReturnStmt*>(s.get()) ||
                dynamic_cast<const BreakStmt*>(s.get()) ||
                dynamic_cast<const ContinueStmt*>(s.get()) ||
                dynamic_cast<const ThrowStmt*>(s.get())) {
                terminated = true;
            }
        }
    }

    void lintStmt(const Stmt* s) {
        if (!s) return;
        if (auto* letS = dynamic_cast<const LetStmt*>(s)) {
            lintExpr(letS->initializer.get());
            declare(letS->name, letS->span);
        } else if (auto* sayS = dynamic_cast<const SayStmt*>(s)) {
            lintExpr(sayS->expr.get());
        } else if (auto* expS = dynamic_cast<const ExprStmt*>(s)) {
            lintExpr(expS->expr.get());
        } else if (auto* blk = dynamic_cast<const BlockStmt*>(s)) {
            scopes_.emplace_back();
            lintStatements(blk->statements);
            checkUnusedInTopScope();
            scopes_.pop_back();
        } else if (auto* ifS = dynamic_cast<const IfStmt*>(s)) {
            lintExpr(ifS->condition.get());
            lintStmt(ifS->thenBranch.get());
            if (ifS->elseBranch) lintStmt(ifS->elseBranch.get());
        } else if (auto* whS = dynamic_cast<const WhileStmt*>(s)) {
            lintExpr(whS->condition.get());
            lintStmt(whS->body.get());
        } else if (auto* forS = dynamic_cast<const ForStmt*>(s)) {
            lintExpr(forS->iterable.get());
            scopes_.emplace_back();
            declare(forS->varName, forS->span);
            markUsed(forS->varName);
            lintStatements(forS->body->statements);
            checkUnusedInTopScope();
            scopes_.pop_back();
        } else if (auto* defS = dynamic_cast<const DefStmt*>(s)) {
            declare(defS->name, defS->span);
            scopes_.emplace_back();
            for (const auto& p : defS->params) {
                if (p.defaultValue) lintExpr(p.defaultValue.get());
                declare(p.name, defS->span);
                markUsed(p.name);
            }
            lintStatements(defS->body->statements);
            checkUnusedInTopScope();
            scopes_.pop_back();
        } else if (auto* retS = dynamic_cast<const ReturnStmt*>(s)) {
            if (retS->value) lintExpr(retS->value.get());
        } else if (auto* tryS = dynamic_cast<const TryStmt*>(s)) {
            lintStmt(tryS->tryBlock.get());
            if (tryS->catchBlock) lintStmt(tryS->catchBlock.get());
            if (tryS->finallyBlock) lintStmt(tryS->finallyBlock.get());
        } else if (auto* thrS = dynamic_cast<const ThrowStmt*>(s)) {
            lintExpr(thrS->value.get());
        } else if (auto* exS = dynamic_cast<const ExportStmt*>(s)) {
            if (exS->decl) lintStmt(exS->decl.get());
            markUsed(exS->symbolName);
        }
    }

    void lintExpr(const Expr* e) {
        if (!e) return;
        if (auto* id = dynamic_cast<const IdentifierExpr*>(e)) {
            markUsed(id->name);
        } else if (auto* un = dynamic_cast<const UnaryExpr*>(e)) {
            lintExpr(un->operand.get());
        } else if (auto* bin = dynamic_cast<const BinaryExpr*>(e)) {
            lintExpr(bin->left.get());
            lintExpr(bin->right.get());
        } else if (auto* log = dynamic_cast<const LogicalExpr*>(e)) {
            lintExpr(log->left.get());
            lintExpr(log->right.get());
        } else if (auto* grp = dynamic_cast<const GroupingExpr*>(e)) {
            lintExpr(grp->inner.get());
        } else if (auto* assign = dynamic_cast<const AssignExpr*>(e)) {
            if (assign->op == "=") {
                if (auto* lid = dynamic_cast<const IdentifierExpr*>(assign->target.get())) {
                    if (auto* rid = dynamic_cast<const IdentifierExpr*>(assign->value.get())) {
                        if (lid->name == rid->name) {
                            warnings.push_back(LintWarning{assign->span, "self-assign",
                                "Suspicious self-assignment '" + lid->name + " = " + rid->name + "'"});
                        }
                    }
                }
            }
            lintExpr(assign->target.get());
            lintExpr(assign->value.get());
        } else if (auto* call = dynamic_cast<const CallExpr*>(e)) {
            lintExpr(call->callee.get());
            for (const auto& a : call->args) lintExpr(a.get());
        } else if (auto* list = dynamic_cast<const ListExpr*>(e)) {
            for (const auto& el : list->elements) lintExpr(el.get());
        } else if (auto* map = dynamic_cast<const MapExpr*>(e)) {
            for (const auto& kv : map->entries) {
                lintExpr(kv.first.get());
                lintExpr(kv.second.get());
            }
        } else if (auto* idx = dynamic_cast<const IndexExpr*>(e)) {
            lintExpr(idx->object.get());
            lintExpr(idx->index.get());
        } else if (auto* sl = dynamic_cast<const SliceExpr*>(e)) {
            lintExpr(sl->object.get());
            if (sl->start) lintExpr(sl->start.get());
            if (sl->end) lintExpr(sl->end.get());
        } else if (auto* mem = dynamic_cast<const MemberExpr*>(e)) {
            lintExpr(mem->object.get());
        } else if (auto* interp = dynamic_cast<const InterpStringExpr*>(e)) {
            for (const auto& ex : interp->exprs) lintExpr(ex.get());
        }
    }
};

} // namespace

std::vector<LintWarning> lintDragonSource(const std::string& source, const std::string& filename) {
    auto prog = parse(tokenize(source, filename));
    LinterVisitor visitor;
    visitor.lint(prog);
    return visitor.warnings;
}

std::string formatLintWarnings(const std::vector<LintWarning>& warnings) {
    std::ostringstream out;
    for (const auto& w : warnings) {
        out << w.span.filename << ":" << w.span.line << ":" << w.span.column
            << ": warning [" << w.rule << "]: " << w.message << "\n";
    }
    return out.str();
}

// ==================== PROFILER ====================

ProfileReport runVmProfiled(const std::string& source,
                            const std::string& filename,
                            RuntimeConfig config) {
    auto prog = parse(tokenize(source, filename));
    SemanticAnalyzer sem;
    sem.analyze(prog);
    BytecodeCompiler compiler;
    auto mod = compiler.compile(prog, filename);

    DragonVM vm(config);
    std::unordered_map<std::string, FunctionProfile> profMap;
    std::vector<std::pair<std::string, std::chrono::steady_clock::time_point>> startTimes;

    vm.setCallHook([&](const std::string& fnName, bool isEnter) {
        auto now = std::chrono::steady_clock::now();
        if (isEnter) {
            profMap[fnName].name = fnName;
            profMap[fnName].calls++;
            startTimes.emplace_back(fnName, now);
        } else if (!startTimes.empty()) {
            auto entry = startTimes.back();
            startTimes.pop_back();
            double ms = std::chrono::duration<double, std::milli>(now - entry.second).count();
            profMap[entry.first].inclusiveMs += ms;
        }
    });

    auto t0 = std::chrono::steady_clock::now();
    vm.execute(mod);
    auto t1 = std::chrono::steady_clock::now();

    ProfileReport report;
    report.totalMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    report.totalInstructions = vm.stepsExecuted();
    report.peakStack = vm.peakStackSize();
    report.maxCallDepth = vm.maxCallDepthSeen();
    report.gcStats = vm.gcStats();
    for (const auto& kv : profMap) {
        report.functions.push_back(kv.second);
    }
    std::sort(report.functions.begin(), report.functions.end(),
              [](const FunctionProfile& a, const FunctionProfile& b) {
                  return a.calls > b.calls;
              });
    return report;
}

std::string formatProfileText(const ProfileReport& r) {
    std::ostringstream out;
    out << "=== Dragon VM Profile ===\n"
        << "Total time:         " << std::fixed << std::setprecision(3) << r.totalMs << " ms\n"
        << "Instructions:       " << r.totalInstructions << "\n"
        << "Peak operand stack: " << r.peakStack << "\n"
        << "Max call depth:     " << r.maxCallDepth << "\n"
        << "GC collections:     " << r.gcStats.totalCollections
        << " (reclaimed=" << r.gcStats.totalReclaimedObjects << ")\n";
    if (!r.functions.empty()) {
        out << "\nFunction Calls:\n";
        for (const auto& f : r.functions) {
            out << "  " << std::setw(24) << std::left << f.name
                << " calls=" << std::setw(8) << f.calls
                << " inclusive=" << std::fixed << std::setprecision(3) << f.inclusiveMs << " ms\n";
        }
    }
    return out.str();
}

std::string formatProfileJson(const ProfileReport& r) {
    std::ostringstream out;
    out << "{\n"
        << "  \"total_ms\": " << r.totalMs << ",\n"
        << "  \"total_instructions\": " << r.totalInstructions << ",\n"
        << "  \"peak_stack\": " << r.peakStack << ",\n"
        << "  \"max_call_depth\": " << r.maxCallDepth << ",\n"
        << "  \"gc_collections\": " << r.gcStats.totalCollections << ",\n"
        << "  \"gc_reclaimed\": " << r.gcStats.totalReclaimedObjects << ",\n"
        << "  \"functions\": [";
    for (size_t i = 0; i < r.functions.size(); ++i) {
        if (i > 0) out << ", ";
        out << "{\"name\":\"" << r.functions[i].name << "\",\"calls\":" << r.functions[i].calls
            << ",\"inclusive_ms\":" << r.functions[i].inclusiveMs << "}";
    }
    out << "]\n}\n";
    return out.str();
}

// ==================== DEBUGGER ====================

int runCliDebugger(const std::string& source,
                   const std::string& filename,
                   std::istream& in,
                   std::ostream& out,
                   RuntimeConfig config) {
    auto prog = parse(tokenize(source, filename));
    SemanticAnalyzer sem;
    sem.analyze(prog);
    BytecodeCompiler compiler;
    auto mod = compiler.compile(prog, filename);

    std::unordered_set<size_t> breakpoints;
    enum class StepMode { PAUSE, STEP_INTO, STEP_OVER, STEP_OUT, CONTINUE };
    StepMode mode = StepMode::PAUSE;
    size_t targetDepth = 0;
    size_t lastPausedLine = 0;

    DragonVM vm(config);
    out << "Dragon Debugger (" << filename << "). Commands: break <line>, clear <line>, step, next, out, continue, bt, locals, quit\n";

    vm.setStepHook([&](const SourceSpan& span, const std::vector<VmFrame>& frames, const std::vector<Value>& stack) -> bool {
        bool shouldPause = false;
        if (breakpoints.count(span.line) && span.line != lastPausedLine) {
            shouldPause = true;
        } else if (mode == StepMode::PAUSE || mode == StepMode::STEP_INTO) {
            if (span.line != lastPausedLine) shouldPause = true;
        } else if (mode == StepMode::STEP_OVER) {
            if (frames.size() <= targetDepth && span.line != lastPausedLine) shouldPause = true;
        } else if (mode == StepMode::STEP_OUT) {
            if (frames.size() < targetDepth && span.line != lastPausedLine) shouldPause = true;
        }

        if (!shouldPause) return true;
        lastPausedLine = span.line;
        out << "[dbg] " << span.filename << ":" << span.line << "\n";

        std::string cmdLine;
        while (true) {
            out << "(dbg) " << std::flush;
            if (!std::getline(in, cmdLine)) return false;
            std::istringstream iss(cmdLine);
            std::string cmd;
            iss >> cmd;
            if (cmd.empty()) continue;

            if (cmd == "c" || cmd == "continue") {
                mode = StepMode::CONTINUE;
                return true;
            }
            if (cmd == "s" || cmd == "step") {
                mode = StepMode::STEP_INTO;
                return true;
            }
            if (cmd == "n" || cmd == "next") {
                mode = StepMode::STEP_OVER;
                targetDepth = frames.size();
                return true;
            }
            if (cmd == "o" || cmd == "out") {
                mode = StepMode::STEP_OUT;
                targetDepth = frames.size();
                return true;
            }
            if (cmd == "break" || cmd == "b") {
                size_t ln = 0;
                if (iss >> ln) {
                    breakpoints.insert(ln);
                    out << "Breakpoint set at line " << ln << "\n";
                }
            } else if (cmd == "clear") {
                size_t ln = 0;
                if (iss >> ln) {
                    breakpoints.erase(ln);
                    out << "Breakpoint cleared at line " << ln << "\n";
                }
            } else if (cmd == "bt") {
                for (int i = static_cast<int>(frames.size()) - 1; i >= 0; --i) {
                    out << "  #" << i << " " << frames[static_cast<size_t>(i)].closure->proto->name << "\n";
                }
            } else if (cmd == "locals") {
                if (!frames.empty()) {
                    size_t base = frames.back().baseSlot;
                    for (size_t i = base; i < stack.size(); ++i) {
                        out << "  slot[" << (i - base) << "] = " << stack[i].toString() << "\n";
                    }
                }
            } else if (cmd == "q" || cmd == "quit") {
                return false;
            } else {
                out << "Unknown command: " << cmd << "\n";
            }
        }
    });

    vm.execute(mod);
    return 0;
}

} // namespace dragon
