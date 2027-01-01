#ifndef DRAGON_OPTIMIZER_H
#define DRAGON_OPTIMIZER_H

#include "bytecode.h"
#include <cstddef>
#include <string>

namespace dragon {

enum class OptimizationLevel {
    O0 = 0,
    O1 = 1
};

struct OptimizationStats {
    size_t instructionsBefore = 0;
    size_t instructionsAfter = 0;
    size_t constantsBefore = 0;
    size_t constantsAfter = 0;
    size_t constantFolds = 0;
    size_t constPropagations = 0;
    size_t controlFlowSimplified = 0;
    size_t deadCodeEliminated = 0;
    size_t peepholeApplied = 0;
    size_t jumpsSimplified = 0;
    size_t constantsCompacted = 0;
    double compileDurationMs = 0.0;
};

size_t countBytecodeInstructions(const BytecodeModule& mod);
size_t countBytecodeConstants(const BytecodeModule& mod);

// Run post-compile bytecode optimization passes and verify the resulting module.
void optimizeBytecodeModule(BytecodeModule& mod,
                            OptimizationLevel level,
                            OptimizationStats* stats = nullptr);

std::string formatOptimizationStats(const OptimizationStats& stats, OptimizationLevel level);

} // namespace dragon

#endif // DRAGON_OPTIMIZER_H
