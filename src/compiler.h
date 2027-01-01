#ifndef DRAGON_COMPILER_H
#define DRAGON_COMPILER_H

#include "ast.h"
#include "bytecode.h"
#include "optimizer.h"

namespace dragon {

class BytecodeCompiler {
public:
    explicit BytecodeCompiler(OptimizationLevel optLevel = OptimizationLevel::O0)
        : optLevel_(optLevel) {}

    BytecodeModule compile(const Program& program, const std::string& moduleName = "<main>");
    void setOptimizationLevel(OptimizationLevel level) { optLevel_ = level; }
    OptimizationLevel optimizationLevel() const { return optLevel_; }
    const OptimizationStats& stats() const { return stats_; }

private:
    struct Local {
        std::string name;
        int depth = 0;
        bool isCaptured = false;
        bool isConst = false;
        bool hasConstVal = false;
        Value constVal;
    };

    struct LoopContext {
        size_t continueTarget = 0;
        int scopeDepth = 0;
        size_t tryDepth = 0;
        std::vector<size_t> breakJumps;
    };

    struct FnState {
        size_t protoIndex = 0;
        int scopeDepth = 0;
        std::vector<Local> locals;
        std::vector<UpvalueDesc> upvalues;
        std::vector<LoopContext> loops;
        std::vector<const BlockStmt*> activeFinallyBlocks;
    };

    OptimizationLevel optLevel_ = OptimizationLevel::O0;
    OptimizationStats stats_;
    BytecodeModule module_;
    std::vector<FnState> states_;

    FnState& cur() { return states_.back(); }
    Chunk& chunk() { return module_.protos[cur().protoIndex].chunk; }

    void emitByte(uint8_t b, const SourceSpan& span);
    void emitOp(OpCode op, const SourceSpan& span);
    void emitOpU16(OpCode op, uint16_t arg, const SourceSpan& span);
    size_t emitJump(OpCode op, const SourceSpan& span);
    void patchJump(size_t offset, const SourceSpan& span);
    void emitLoop(size_t loopStart, const SourceSpan& span);
    uint16_t makeStringConst(const std::string& s);

    void beginScope();
    void endScope(const SourceSpan& span);
    void addLocal(const std::string& name, bool isConst);
    int resolveLocal(size_t stateIdx, const std::string& name, bool* outIsConst = nullptr);
    int resolveUpvalue(size_t stateIdx, const std::string& name, bool* outIsConst = nullptr);

    void compileStmt(const Stmt* stmt);
    void compileBlock(const BlockStmt* block);
    void compileFunction(const std::string& name,
                         const std::vector<ParamSpec>& params,
                         const BlockStmt* body,
                         const SourceSpan& span,
                         bool hasThis = false);
    void compileExpr(const Expr* expr);
    bool tryConstantFold(const Expr* expr);
    bool tryEvalPureLiteral(const Expr* expr, Value& outVal) const;
    void emitConstantValue(const Value& val, const SourceSpan& span);
};

} // namespace dragon

#endif // DRAGON_COMPILER_H
