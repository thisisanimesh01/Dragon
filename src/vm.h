#ifndef DRAGON_VM_H
#define DRAGON_VM_H

#include "bytecode.h"
#include "gc.h"
#include "interpreter.h"
#include "optimizer.h"
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace dragon {

class GcUpvalue : public GcObject {
public:
    size_t stackIndex = 0;
    bool isOpen = true;
    Value closed;

    explicit GcUpvalue(size_t idx) : stackIndex(idx) {}
    size_t approxSize() const override { return sizeof(*this); }
    void trace(const std::function<void(GcObject*)>&) override {}
};

class GcClosure : public GcObject {
public:
    const BytecodeModule* module = nullptr;
    const FunctionProto* proto = nullptr;
    std::shared_ptr<Environment> moduleEnv;
    std::vector<GcUpvalue*> upvalues;
    StructInstancePtr boundThis;

    explicit GcClosure(const FunctionProto* p,
                       const BytecodeModule* m = nullptr,
                       std::shared_ptr<Environment> env = nullptr,
                       StructInstancePtr bt = nullptr)
        : module(m), proto(p), moduleEnv(std::move(env)), boundThis(std::move(bt)) {}

    size_t approxSize() const override {
        return sizeof(*this) + upvalues.capacity() * sizeof(GcUpvalue*);
    }

    void trace(const std::function<void(GcObject*)>& markFn) override {
        for (GcUpvalue* uv : upvalues) {
            markFn(uv);
        }
    }
};

struct VmFrame {
    enum class PendingExitType { NONE, RETURN, THROW };
    GcClosure* closure = nullptr;
    size_t ip = 0;
    size_t baseSlot = 0;
    PendingExitType pendingType = PendingExitType::NONE;
    Value pendingValue;
};

struct VmTryHandler {
    size_t frameIndex = 0;
    size_t stackDepth = 0;
    uint16_t catchIp = 0xFFFF;
    uint16_t finallyIp = 0xFFFF;
};

class DragonVM {
public:
    explicit DragonVM(RuntimeConfig config = {});
    ~DragonVM();

    Value execute(const BytecodeModule& mod);
    GcStats gcStats() const { return gc_.stats(); }
    size_t stepsExecuted() const { return steps_; }
    size_t callsExecuted() const { return callsExecuted_; }
    size_t peakStackSize() const { return peakStack_; }
    size_t maxCallDepthSeen() const { return maxDepthSeen_; }
    const std::unordered_map<std::string, ModulePtr>& vmModuleCache() const { return vmModuleCache_; }

    // Bridge for native higher-order functions (std/collections map/filter/reduce)
    Value invokeClosure(GcClosure* closure, const std::vector<Value>& args, const SourceSpan& span);
    Value callModuleExport(const std::string& modPath,
                           const std::string& exportName,
                           const std::vector<Value>& args,
                           const SourceSpan& span);

    using StepHook = std::function<bool(const SourceSpan&, const std::vector<VmFrame>&, const std::vector<Value>&)>;
    using CallHook = std::function<void(const std::string& fnName, bool isEnter)>;
    void setStepHook(StepHook hook) { stepHook_ = std::move(hook); }
    void setCallHook(CallHook hook) { callHook_ = std::move(hook); }
    void setOptimizationLevel(OptimizationLevel level);
    OptimizationLevel optimizationLevel() const { return optLevel_; }

private:
    RuntimeConfig config_;
    OptimizationLevel optLevel_ = OptimizationLevel::O0;
    GcHeap gc_;
    Interpreter bridgeInterp_; // provides shared globals, stdlib, and path/sandbox resolution
    std::vector<std::shared_ptr<const BytecodeModule>> loadedModules_;
    std::unordered_map<std::string, ModulePtr> vmModuleCache_;
    std::vector<std::string> vmLoadingStack_;
    std::vector<std::shared_ptr<Environment>> vmModuleEnvs_;
    ModulePtr currentModule_;
    StepHook stepHook_;
    CallHook callHook_;

    std::vector<Value> stack_;
    std::vector<VmFrame> frames_;
    std::vector<GcUpvalue*> openUpvalues_;
    std::vector<VmTryHandler> tryStack_;
    std::vector<CallablePtr> activeCallables_;
    std::vector<std::vector<Value>> nativeArgRoots_;

    size_t steps_ = 0;
    size_t callsExecuted_ = 0;
    size_t peakStack_ = 0;
    size_t maxDepthSeen_ = 0;

    void push(Value v);
    Value pop();
    const Value& peek(size_t dist = 0) const;

    GcUpvalue* captureUpvalue(size_t stackSlot);
    void closeUpvalues(size_t lastSlot);
    void collectGarbage();
    ModulePtr loadVmModule(const std::string& importPath,
                           const std::string& importerFile,
                           const SourceSpan& span);
    [[noreturn]] void vmError(const SourceSpan& span, const std::string& msg);
    bool handleThrownValue(const Value& thrown, const SourceSpan& span, size_t minFrameDepth = 0);

    Value runLoop(size_t targetFrameDepth);
    void callClosure(GcClosure* closure, uint8_t argCount, const SourceSpan& span);
    Value applyBinOp(const std::string& op, const Value& a, const Value& b, const SourceSpan& span);
};

} // namespace dragon

#endif // DRAGON_VM_H
