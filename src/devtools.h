#ifndef DRAGON_DEVTOOLS_H
#define DRAGON_DEVTOOLS_H

#include "ast.h"
#include "diagnostic.h"
#include "interpreter.h"
#include "vm.h"
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace dragon {

// ---------------- Formatter (DRAGON-22) ----------------
std::string formatDragonSource(const std::string& source);

// ---------------- Linter (DRAGON-22) ----------------
struct LintWarning {
    SourceSpan span;
    std::string rule;
    std::string message;
};

std::vector<LintWarning> lintDragonSource(const std::string& source, const std::string& filename = "<input>");
std::string formatLintWarnings(const std::vector<LintWarning>& warnings);

// ---------------- Profiler (DRAGON-21) ----------------
struct FunctionProfile {
    std::string name;
    size_t calls = 0;
    double inclusiveMs = 0.0;
};

struct ProfileReport {
    double totalMs = 0.0;
    size_t totalInstructions = 0;
    size_t peakStack = 0;
    size_t maxCallDepth = 0;
    GcStats gcStats;
    std::vector<FunctionProfile> functions;
};

ProfileReport runVmProfiled(const std::string& source,
                            const std::string& filename,
                            RuntimeConfig config = {});
std::string formatProfileText(const ProfileReport& report);
std::string formatProfileJson(const ProfileReport& report);

// ---------------- Debugger (DRAGON-20) ----------------
int runCliDebugger(const std::string& source,
                   const std::string& filename,
                   std::istream& in = std::cin,
                   std::ostream& out = std::cout,
                   RuntimeConfig config = {});

} // namespace dragon

#endif // DRAGON_DEVTOOLS_H
