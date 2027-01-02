#ifndef DRAGON_INTERPRETER_H
#define DRAGON_INTERPRETER_H

#include "ast.h"
#include "environment.h"
#include "module_loader.h"
#include "value.h"
#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace dragon {

struct RuntimePermissions {
    bool allowNet = false;
    bool allowHttp = false;
    bool allowEnv = false;
    bool allowProcess = false;
    bool allowFsRead = true;
    bool allowFsWrite = true;
    std::vector<std::string> netAllowHosts;
    std::vector<std::string> httpAllowHosts;
    std::vector<std::string> processAllowlist;
};

struct RuntimeConfig {
    size_t maxCallDepth = 256;
    size_t maxSteps = 10000000; // 0 = unlimited
    std::string sandboxRoot;
    std::vector<std::string> modulePaths;
    RuntimePermissions permissions;
    std::atomic<bool>* cancelFlag = nullptr;
    std::shared_ptr<void> concurrencyState;
    bool useVmEngine = false;
    int vmOptLevel = 0;
    size_t taskNestingDepth = 0;
    size_t maxWorkers = 4;
};

class Interpreter {
public:
    explicit Interpreter(RuntimeConfig config = {});
    ~Interpreter();

    void execute(const Program& program, bool allowGlobalRedefine = false);
    void executeModule(const Program& program, const ModulePtr& mod);
    Value evaluateExpression(const Expr* expr);

    const std::shared_ptr<Environment>& globals() const { return globals_; }
    const RuntimeConfig& config() const { return config_; }
    void setVmOptLevel(int lvl) { config_.vmOptLevel = lvl; }
    ModuleLoader& moduleLoader() { return moduleLoader_; }
    const ModuleLoader& moduleLoader() const { return moduleLoader_; }
    std::shared_ptr<void>& netState() { return netState_; }
    size_t stepsExecuted() const { return steps_; }
    void resetSteps() { steps_ = 0; }

private:
    friend class UserFunction;

    RuntimeConfig config_;
    std::shared_ptr<Environment> globals_;
    std::shared_ptr<Environment> env_;
    ModuleLoader moduleLoader_;
    ModulePtr currentModule_;
    std::shared_ptr<void> netState_;
    std::vector<std::weak_ptr<Environment>> allEnvs_;
    size_t nextPruneSize_ = 1024;
    size_t nextCycleCollectSize_ = 2048;
    std::vector<std::string> callStack_;
    size_t steps_ = 0;

    std::shared_ptr<Environment> createEnv(std::shared_ptr<Environment> parent);
    void pruneExpiredEnvs();
    void collectUnreachableCycles();

    void countStep(const SourceSpan& span);
    void executeStmt(const Stmt* stmt, bool allowRedefine);
    void executeBlock(const BlockStmt* block, const std::shared_ptr<Environment>& blockEnv);

    Value evalExpr(const Expr* expr);
    Value evalUnary(const UnaryExpr* expr);
    Value evalBinary(const BinaryExpr* expr);
    Value applyBinaryOp(const std::string& op, const Value& left, const Value& right, const SourceSpan& span);
    Value evalLogical(const LogicalExpr* expr);
    Value evalAssign(const AssignExpr* expr);
    Value evalCall(const CallExpr* expr);
    Value evalIndex(const IndexExpr* expr);
    Value evalSlice(const SliceExpr* expr);
    Value evalMember(const MemberExpr* expr);

    [[noreturn]] void runtimeError(const SourceSpan& span, const std::string& message);
};

} // namespace dragon

#endif // DRAGON_INTERPRETER_H
