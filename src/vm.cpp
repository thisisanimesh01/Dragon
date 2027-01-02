#include "vm.h"

#include "compiler.h"
#include "lexer.h"
#include "parser.h"
#include "semantic.h"
#include "stdlib_modules.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <unordered_set>

namespace dragon {

namespace {

struct VmThrownSignal {
    Value value;
    SourceSpan span;
};

class VmClosureCallable : public Callable {
public:
    VmClosureCallable(DragonVM* vm, GcClosure* closure)
        : vm_(vm), closure_(closure) {}

    std::string name() const override { return closure_->proto->name; }
    size_t minArity() const override { return closure_->proto->minArity; }
    size_t maxArity() const override {
        return closure_->proto->hasVariadic ? std::numeric_limits<size_t>::max()
                                            : closure_->proto->maxArity;
    }
    GcClosure* rawClosure() const { return closure_; }

    Value call(Interpreter&, const std::vector<Value>& args, const SourceSpan& callSpan) override {
        return vm_->invokeClosure(closure_, args, callSpan);
    }

private:
    DragonVM* vm_;
    GcClosure* closure_;
};

bool vmAddOverflow(int64_t a, int64_t b, int64_t& out) {
    if ((b > 0 && a > std::numeric_limits<int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<int64_t>::min() - b)) {
        return true;
    }
    out = a + b;
    return false;
}

bool vmSubOverflow(int64_t a, int64_t b, int64_t& out) {
    if ((b < 0 && a > std::numeric_limits<int64_t>::max() + b) ||
        (b > 0 && a < std::numeric_limits<int64_t>::min() + b)) {
        return true;
    }
    out = a - b;
    return false;
}

bool vmMulOverflow(int64_t a, int64_t b, int64_t& out) {
    if (a == 0 || b == 0) {
        out = 0;
        return false;
    }
    if (a > 0) {
        if (b > 0) {
            if (a > std::numeric_limits<int64_t>::max() / b) return true;
        } else {
            if (b < std::numeric_limits<int64_t>::min() / a) return true;
        }
    } else {
        if (b > 0) {
            if (a < std::numeric_limits<int64_t>::min() / b) return true;
        } else {
            if (b < std::numeric_limits<int64_t>::max() / a) return true;
        }
    }
    out = a * b;
    return false;
}

} // namespace

DragonVM::DragonVM(RuntimeConfig config)
    : config_(std::move(config)),
      bridgeInterp_([&]() {
          RuntimeConfig c = config_;
          c.useVmEngine = true;
          c.vmOptLevel = 0;
          return c;
      }()) {
    config_.useVmEngine = true;
    stack_.reserve(256);
    frames_.reserve(64);
}

void DragonVM::setOptimizationLevel(OptimizationLevel level) {
    optLevel_ = level;
    config_.vmOptLevel = static_cast<int>(level);
    bridgeInterp_.setVmOptLevel(static_cast<int>(level));
}

DragonVM::~DragonVM() {
    stack_.clear();
    frames_.clear();
    openUpvalues_.clear();
    activeCallables_.clear();
    vmModuleCache_.clear();
    vmModuleEnvs_.clear();
    loadedModules_.clear();
    gc_.freeAll();
}

void DragonVM::push(Value v) {
    if (stack_.size() >= 65536) {
        vmError(SourceSpan{}, "VM operand stack overflow (65536)");
    }
    stack_.push_back(std::move(v));
    if (stack_.size() > peakStack_) {
        peakStack_ = stack_.size();
    }
}

Value DragonVM::pop() {
    if (stack_.empty()) {
        vmError(SourceSpan{}, "VM operand stack underflow");
    }
    Value v = std::move(stack_.back());
    stack_.pop_back();
    return v;
}

const Value& DragonVM::peek(size_t dist) const {
    if (dist >= stack_.size()) {
        throw DragonError(ErrorCategory::Runtime, SourceSpan{}, "VM operand stack underflow");
    }
    return stack_[stack_.size() - 1 - dist];
}

GcUpvalue* DragonVM::captureUpvalue(size_t stackSlot) {
    for (GcUpvalue* uv : openUpvalues_) {
        if (uv->isOpen && uv->stackIndex == stackSlot) {
            return uv;
        }
    }
    GcUpvalue* created = gc_.allocate<GcUpvalue>(stackSlot);
    openUpvalues_.push_back(created);
    return created;
}

void DragonVM::closeUpvalues(size_t lastSlot) {
    for (auto it = openUpvalues_.begin(); it != openUpvalues_.end();) {
        GcUpvalue* uv = *it;
        if (uv->isOpen && uv->stackIndex >= lastSlot) {
            if (uv->stackIndex < stack_.size()) {
                uv->closed = stack_[uv->stackIndex];
            }
            uv->isOpen = false;
            it = openUpvalues_.erase(it);
        } else {
            ++it;
        }
    }
}

void DragonVM::collectGarbage() {
    std::vector<GcObject*> grayObjects;
    std::vector<Value> valueWorklist;
    std::unordered_set<const void*> visitedContainers;

    auto markObj = [&](GcObject* obj) {
        if (!obj || obj->marked) return;
        obj->marked = true;
        grayObjects.push_back(obj);
    };

    auto pushVal = [&](const Value& v) {
        if (v.isCallable() || v.isList() || v.isMap() || v.isStructInstance() ||
            v.isStructType() || v.isModule()) {
            valueWorklist.push_back(v);
        }
    };

    auto drainValues = [&]() {
        while (!valueWorklist.empty()) {
            Value v = std::move(valueWorklist.back());
            valueWorklist.pop_back();
            if (v.isCallable()) {
                if (auto* vc = dynamic_cast<const VmClosureCallable*>(v.asCallable().get())) {
                    markObj(vc->rawClosure());
                }
            } else if (v.isList()) {
                const void* ptr = v.asList().get();
                if (visitedContainers.insert(ptr).second) {
                    for (const auto& el : *v.asList()) pushVal(el);
                }
            } else if (v.isMap()) {
                const void* ptr = v.asMap().get();
                if (visitedContainers.insert(ptr).second) {
                    for (const auto& kv : v.asMap()->entries) pushVal(kv.second);
                }
            } else if (v.isStructInstance()) {
                const void* ptr = v.asStructInstance().get();
                if (visitedContainers.insert(ptr).second) {
                    for (const auto& kv : v.asStructInstance()->fields) pushVal(kv.second);
                }
            } else if (v.isStructType()) {
                const void* ptr = v.asStructType().get();
                if (visitedContainers.insert(ptr).second) {
                    for (const auto& m : v.asStructType()->methods) {
                        if (auto* vc = dynamic_cast<const VmClosureCallable*>(m.second.get())) {
                            markObj(vc->rawClosure());
                        }
                    }
                }
            } else if (v.isModule()) {
                const void* ptr = v.asModule().get();
                if (visitedContainers.insert(ptr).second) {
                    for (const auto& ex : v.asModule()->exports) pushVal(ex.second);
                }
            }
        }
    };

    // Trace all VM execution & exception roots
    for (const auto& v : stack_) pushVal(v);
    for (const auto& f : frames_) {
        markObj(f.closure);
        if (f.pendingType != VmFrame::PendingExitType::NONE) pushVal(f.pendingValue);
    }
    for (GcUpvalue* uv : openUpvalues_) markObj(uv);
    for (const auto& argVec : nativeArgRoots_) {
        for (const auto& a : argVec) pushVal(a);
    }
    for (const auto& kv : bridgeInterp_.globals()->values()) pushVal(kv.second);
    for (const auto& mkv : bridgeInterp_.moduleLoader().cache()) {
        if (mkv.second) pushVal(Value(mkv.second));
    }
    for (const auto& mkv : vmModuleCache_) {
        if (mkv.second) pushVal(Value(mkv.second));
    }
    for (const auto& menv : vmModuleEnvs_) {
        if (menv) {
            for (const auto& kv : menv->values()) pushVal(kv.second);
        }
    }
    if (currentModule_) pushVal(Value(currentModule_));

    // Iterative mark closure over both GcObject graph and Value containers
    gc_.collect([&](const std::function<void(GcObject*)>& mark) {
        drainValues();
        while (!grayObjects.empty()) {
            GcObject* obj = grayObjects.back();
            grayObjects.pop_back();
            mark(obj);
            if (auto* cl = dynamic_cast<GcClosure*>(obj)) {
                for (GcUpvalue* uv : cl->upvalues) markObj(uv);
                if (cl->boundThis) pushVal(Value(cl->boundThis));
            } else if (auto* uv = dynamic_cast<GcUpvalue*>(obj)) {
                if (!uv->isOpen) pushVal(uv->closed);
            }
            drainValues();
        }
    });
}

void DragonVM::vmError(const SourceSpan& span, const std::string& msg) {
    std::vector<std::string> cs;
    for (size_t i = 0; i < frames_.size(); ++i) {
        if (frames_[i].closure && frames_[i].closure->proto) {
            std::string entry = frames_[i].closure->proto->name;
            if (i > 0 && frames_[i - 1].closure && frames_[i - 1].closure->proto) {
                const auto& callerSpans = frames_[i - 1].closure->proto->chunk.spans;
                size_t callIp = frames_[i - 1].ip > 0 ? frames_[i - 1].ip - 1 : 0;
                if (callIp < callerSpans.size()) {
                    const SourceSpan& csSpan = callerSpans[callIp];
                    entry += " (" + csSpan.filename + ":" + std::to_string(csSpan.line) + ")";
                }
            }
            cs.push_back(std::move(entry));
        }
    }
    throw DragonError(ErrorCategory::Runtime, span, msg, std::move(cs));
}

bool DragonVM::handleThrownValue(const Value& thrown, const SourceSpan& span, size_t minFrameDepth) {
    while (!tryStack_.empty()) {
        if (tryStack_.back().frameIndex < minFrameDepth) {
            return false;
        }
        VmTryHandler h = tryStack_.back();
        tryStack_.pop_back();
        while (frames_.size() > h.frameIndex + 1) {
            closeUpvalues(frames_.back().baseSlot);
            frames_.pop_back();
        }
        closeUpvalues(h.stackDepth);
        stack_.resize(h.stackDepth);

        if (h.catchIp != 0xFFFF) {
            push(thrown);
            frames_.back().ip = h.catchIp;
            return true;
        }
        if (h.finallyIp != 0xFFFF) {
            frames_.back().pendingType = VmFrame::PendingExitType::THROW;
            frames_.back().pendingValue = thrown;
            frames_.back().ip = h.finallyIp;
            return true;
        }
    }
    (void)span;
    return false;
}

Value DragonVM::applyBinOp(const std::string& op, const Value& left, const Value& right, const SourceSpan& span) {
    if (op == "==") return Value(left.equals(right));
    if (op == "!=") return Value(!left.equals(right));

    if (op == "in") {
        if (right.isList()) {
            for (const auto& item : *right.asList()) {
                if (left.equals(item)) return Value(true);
            }
            return Value(false);
        }
        if (right.isString()) {
            if (!left.isString()) vmError(span, "Left operand of 'in' for string must be a string");
            return Value(right.asString().find(left.asString()) != std::string::npos);
        }
        if (right.isMap()) {
            MapKey key;
            if (!toMapKey(left, key)) return Value(false);
            return Value(right.asMap()->entries.find(key) != right.asMap()->entries.end());
        }
        vmError(span, "Right operand of 'in' must be a list, map, or string");
    }

    if (op == "+" && left.isString() && right.isString()) {
        return Value(left.asString() + right.asString());
    }
    if (op == "+" && left.isList() && right.isList()) {
        auto combined = std::make_shared<std::vector<Value>>(*left.asList());
        combined->insert(combined->end(), right.asList()->begin(), right.asList()->end());
        return Value(combined);
    }
    if (left.isString() && right.isString() && (op == "<" || op == "<=" || op == ">" || op == ">=")) {
        if (op == "<") return Value(left.asString() < right.asString());
        if (op == "<=") return Value(left.asString() <= right.asString());
        if (op == ">") return Value(left.asString() > right.asString());
        return Value(left.asString() >= right.asString());
    }
    if (left.isInt() && right.isInt()) {
        int64_t a = left.asInt(), b = right.asInt(), out = 0;
        if (op == "+") { if (vmAddOverflow(a, b, out)) vmError(span, "Integer addition overflow"); return Value(out); }
        if (op == "-") { if (vmSubOverflow(a, b, out)) vmError(span, "Integer subtraction overflow"); return Value(out); }
        if (op == "*") { if (vmMulOverflow(a, b, out)) vmError(span, "Integer multiplication overflow"); return Value(out); }
        if (op == "/") {
            if (b == 0) vmError(span, "Division by zero");
            if (a == std::numeric_limits<int64_t>::min() && b == -1) vmError(span, "Integer division overflow");
            return Value(a / b);
        }
        if (op == "%") {
            if (b == 0) vmError(span, "Modulo by zero");
            if (a == std::numeric_limits<int64_t>::min() && b == -1) vmError(span, "Integer modulo overflow");
            return Value(a % b);
        }
        if (op == "<") return Value(a < b);
        if (op == "<=") return Value(a <= b);
        if (op == ">") return Value(a > b);
        if (op == ">=") return Value(a >= b);
    }
    if (left.isNumber() && right.isNumber()) {
        if (op == "<" || op == "<=" || op == ">" || op == ">=") {
            bool unordered = false;
            int cmp = compareNumbers(left, right, unordered);
            if (unordered) return Value(false);
            if (op == "<") return Value(cmp < 0);
            if (op == "<=") return Value(cmp <= 0);
            if (op == ">") return Value(cmp > 0);
            return Value(cmp >= 0);
        }
        double a = left.toDouble(), b = right.toDouble();
        if (op == "+") return Value(a + b);
        if (op == "-") return Value(a - b);
        if (op == "*") return Value(a * b);
        if (op == "/") {
            if (b == 0.0) vmError(span, "Division by zero");
            return Value(a / b);
        }
        if (op == "%") vmError(span, "Modulo '%' requires integer operands");
    }
    vmError(span, "Invalid operands for '" + op + "': " + left.typeName() + " and " + right.typeName());
}

void DragonVM::callClosure(GcClosure* closure, uint8_t argCount, const SourceSpan& span) {
    const FunctionProto* proto = closure->proto;
    if (argCount < proto->minArity ||
        (!proto->hasVariadic && argCount > proto->maxArity)) {
        vmError(span, "Function '" + proto->name + "' arity mismatch");
    }
    if (frames_.size() >= config_.maxCallDepth) {
        vmError(span, "Maximum call stack depth (" + std::to_string(config_.maxCallDepth) + ") exceeded");
    }

    size_t calleeSlot = stack_.size() - 1 - argCount;
    if (closure->boundThis) {
        stack_[calleeSlot] = Value(closure->boundThis);
    }

    size_t regularCount = proto->hasVariadic ? proto->defaultProtos.size() - 1 : proto->defaultProtos.size();
    std::vector<Value> extraArgs;
    if (proto->hasVariadic && argCount > regularCount) {
        for (size_t i = regularCount; i < argCount; ++i) {
            extraArgs.push_back(stack_[calleeSlot + 1 + i]);
        }
        stack_.resize(calleeSlot + 1 + regularCount);
    }

    // Fill defaults for omitted optional parameters
    for (size_t i = argCount; i < regularCount; ++i) {
        uint16_t dpIdx = proto->defaultProtos[i];
        if (dpIdx != 0xFFFF) {
            const BytecodeModule* mod = closure->module;
            if (!mod) {
                vmError(span, "Closure missing owning bytecode module");
            }
            if (dpIdx >= mod->protos.size()) {
                vmError(span, "Default parameter prototype index out of bounds");
            }
            GcClosure* defCl = gc_.allocate<GcClosure>(&mod->protos[dpIdx], mod, closure->moduleEnv);
            if (defCl->proto->upvalueCount > closure->upvalues.size()) {
                vmError(span, "Default parameter upvalue count exceeds closure upvalues");
            }
            for (size_t u = 0; u < defCl->proto->upvalueCount; ++u) {
                defCl->upvalues.push_back(closure->upvalues[u]);
            }
            Value defVal = invokeClosure(defCl, {}, span);
            push(std::move(defVal));
        } else {
            push(Value());
        }
    }

    if (proto->hasVariadic) {
        auto rest = std::make_shared<std::vector<Value>>(std::move(extraArgs));
        push(Value(rest));
    }

    frames_.push_back(VmFrame{closure, 0, calleeSlot, VmFrame::PendingExitType::NONE, Value()});
    callsExecuted_++;
    if (frames_.size() > maxDepthSeen_) {
        maxDepthSeen_ = frames_.size();
    }
    if (callHook_) {
        callHook_(proto->name, true);
    }
}

Value DragonVM::invokeClosure(GcClosure* closure, const std::vector<Value>& args, const SourceSpan& span) {
    if (args.size() > 255) {
        vmError(span, "Too many arguments passed to closure (max 255)");
    }
    size_t targetDepth = frames_.size();
    push(Value(std::make_shared<VmClosureCallable>(this, closure)));
    for (const auto& a : args) {
        push(a);
    }
    callClosure(closure, static_cast<uint8_t>(args.size()), span);
    return runLoop(targetDepth);
}

Value DragonVM::callModuleExport(const std::string& modPath,
                                 const std::string& exportName,
                                 const std::vector<Value>& args,
                                 const SourceSpan& span) {
    ModulePtr mod;
    if (modPath.rfind("std/", 0) == 0) {
        mod = createStdlibModule(bridgeInterp_, modPath, span);
    } else {
        mod = loadVmModule(modPath, "", span);
    }
    auto it = mod->exports.find(exportName);
    if (it == mod->exports.end()) {
        vmError(span, "Module '" + modPath + "' does not export '" + exportName + "'");
    }
    if (!it->second.isCallable()) {
        vmError(span, "Export '" + exportName + "' in '" + modPath + "' is not callable");
    }
    auto fn = it->second.asCallable();
    if (args.size() < fn->minArity() || args.size() > fn->maxArity()) {
        vmError(span, "Function '" + exportName + "' arity mismatch");
    }
    return fn->call(bridgeInterp_, args, span);
}

Value DragonVM::execute(const BytecodeModule& mod) {
    verifyBytecodeModule(mod);
    auto storedMod = std::make_shared<BytecodeModule>(mod);
    loadedModules_.push_back(storedMod);

    GcClosure* mainClosure = gc_.allocate<GcClosure>(
        &storedMod->protos[0], storedMod.get(), bridgeInterp_.globals());
    push(Value(std::make_shared<VmClosureCallable>(this, mainClosure)));
    frames_.push_back(VmFrame{mainClosure, 0, 0, VmFrame::PendingExitType::NONE, Value()});
    return runLoop(0);
}

ModulePtr DragonVM::loadVmModule(const std::string& importPath,
                                 const std::string& importerFile,
                                 const SourceSpan& span) {
    if (importPath.rfind("std/", 0) == 0) {
        return bridgeInterp_.moduleLoader().loadModule(bridgeInterp_, importPath, importerFile, span);
    }

    std::string canonPath = bridgeInterp_.moduleLoader().resolvePath(importPath, importerFile, span);

    auto cacheIt = vmModuleCache_.find(canonPath);
    if (cacheIt != vmModuleCache_.end()) {
        return cacheIt->second;
    }

    if (std::find(vmLoadingStack_.begin(), vmLoadingStack_.end(), canonPath) != vmLoadingStack_.end()) {
        vmError(span, "Circular module import detected: " + canonPath);
    }

    std::ifstream file(canonPath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        vmError(span, "Could not open module: " + canonPath);
    }
    std::streamsize sz = file.tellg();
    constexpr size_t kMaxModuleBytes = 16ULL * 1024ULL * 1024ULL;
    if (sz < 0 || static_cast<size_t>(sz) > kMaxModuleBytes) {
        vmError(span, "Imported module exceeds maximum 16 MiB size limit: " + canonPath);
    }
    file.seekg(0, std::ios::beg);
    std::string source(static_cast<size_t>(sz), '\0');
    if (sz > 0 && !file.read(&source[0], sz)) {
        vmError(span, "Failed to read module: " + canonPath);
    }

    vmLoadingStack_.push_back(canonPath);
    struct StackPopGuard {
        std::vector<std::string>& s;
        ~StackPopGuard() { if (!s.empty()) s.pop_back(); }
    } popGuard{vmLoadingStack_};

    auto tokens = tokenize(source, canonPath);
    Program program = parse(tokens);
    SemanticAnalyzer sem;
    sem.analyze(program);
    BytecodeCompiler compiler(optLevel_);
    BytecodeModule compiled = compiler.compile(program, canonPath);
    verifyBytecodeModule(compiled);

    auto storedMod = std::make_shared<BytecodeModule>(std::move(compiled));
    auto modEnv = std::make_shared<Environment>(bridgeInterp_.globals());
    auto mod = std::make_shared<ModuleData>();
    mod->name = ModuleLoader::defaultAliasFor(importPath);
    mod->canonicalPath = canonPath;

    loadedModules_.push_back(storedMod);
    vmModuleEnvs_.push_back(modEnv);
    bool committed = false;
    struct CleanupOnFailure {
        std::vector<std::shared_ptr<const BytecodeModule>>& mods;
        std::vector<std::shared_ptr<Environment>>& envs;
        ModulePtr& curMod;
        ModulePtr prevMod;
        bool& committed;
        ~CleanupOnFailure() {
            curMod = prevMod;
            if (!committed) {
                if (!envs.empty()) envs.pop_back();
                if (!mods.empty()) mods.pop_back();
            }
        }
    } cleanup{loadedModules_, vmModuleEnvs_, currentModule_, currentModule_, committed};

    currentModule_ = mod;
    GcClosure* modClosure = gc_.allocate<GcClosure>(&storedMod->protos[0], storedMod.get(), modEnv);
    invokeClosure(modClosure, {}, span);

    committed = true;
    vmModuleCache_[canonPath] = mod;
    return mod;
}

Value DragonVM::runLoop(size_t targetFrameDepth) {
    auto readU16 = [&](VmFrame& f) -> uint16_t {
        const auto& code = f.closure->proto->chunk.code;
        uint16_t v = static_cast<uint16_t>(code[f.ip]) |
                     (static_cast<uint16_t>(code[f.ip + 1]) << 8);
        f.ip += 2;
        return v;
    };

    while (frames_.size() > targetFrameDepth) {
        VmFrame& frame = frames_.back();
        const Chunk& chunk = frame.closure->proto->chunk;
        if (frame.ip >= chunk.code.size()) {
            closeUpvalues(frame.baseSlot);
            frames_.pop_back();
            pop();
            push(Value());
            if (frames_.size() == targetFrameDepth) return pop();
            continue;
        }

        static const SourceSpan kEmptySpan{};
        const SourceSpan& span = frame.ip < chunk.spans.size() ? chunk.spans[frame.ip] : kEmptySpan;
        if (config_.cancelFlag && config_.cancelFlag->load(std::memory_order_relaxed)) {
            vmError(span, "Task cancelled");
        }
        steps_++;
        if (config_.maxSteps > 0 && steps_ > config_.maxSteps) {
            vmError(span, "Execution step budget (" + std::to_string(config_.maxSteps) + ") exceeded");
        }
        if (gc_.shouldCollect()) {
            collectGarbage();
        }
        if (stepHook_) {
            if (!stepHook_(span, frames_, stack_)) {
                return Value();
            }
        }

        OpCode op = static_cast<OpCode>(chunk.code[frame.ip++]);
        try {
            switch (op) {
                case OpCode::OP_CONSTANT: {
                    uint16_t idx = readU16(frame);
                    push(chunk.constants[idx]);
                    break;
                }
                case OpCode::OP_NULL: push(Value()); break;
                case OpCode::OP_TRUE: push(Value(true)); break;
                case OpCode::OP_FALSE: push(Value(false)); break;
                case OpCode::OP_POP: pop(); break;
                case OpCode::OP_DUP: push(peek(0)); break;

                case OpCode::OP_DEFINE_GLOBAL: {
                    uint16_t nameIdx = readU16(frame);
                    bool isConst = chunk.code[frame.ip++] != 0;
                    const std::string& name = chunk.constants[nameIdx].asString();
                    Environment* env = frame.closure->moduleEnv ? frame.closure->moduleEnv.get() : bridgeInterp_.globals().get();
                    env->define(name, pop(), true, span, isConst);
                    break;
                }
                case OpCode::OP_GET_GLOBAL: {
                    uint16_t nameIdx = readU16(frame);
                    const std::string& name = chunk.constants[nameIdx].asString();
                    Environment* env = frame.closure->moduleEnv ? frame.closure->moduleEnv.get() : bridgeInterp_.globals().get();
                    push(env->get(name, span));
                    break;
                }
                case OpCode::OP_SET_GLOBAL: {
                    uint16_t nameIdx = readU16(frame);
                    const std::string& name = chunk.constants[nameIdx].asString();
                    Environment* env = frame.closure->moduleEnv ? frame.closure->moduleEnv.get() : bridgeInterp_.globals().get();
                    env->assign(name, peek(0), span);
                    break;
                }
                case OpCode::OP_GET_LOCAL: {
                    uint16_t slot = readU16(frame);
                    size_t idx = frame.baseSlot + slot;
                    if (idx >= stack_.size()) vmError(span, "Local variable slot out of bounds");
                    push(stack_[idx]);
                    break;
                }
                case OpCode::OP_SET_LOCAL: {
                    uint16_t slot = readU16(frame);
                    size_t idx = frame.baseSlot + slot;
                    if (idx >= stack_.size()) vmError(span, "Local variable slot out of bounds");
                    stack_[idx] = peek(0);
                    break;
                }
                case OpCode::OP_GET_UPVALUE: {
                    uint16_t slot = readU16(frame);
                    if (slot >= frame.closure->upvalues.size()) vmError(span, "Upvalue slot out of bounds");
                    GcUpvalue* uv = frame.closure->upvalues[slot];
                    push(uv->isOpen ? stack_[uv->stackIndex] : uv->closed);
                    break;
                }
                case OpCode::OP_SET_UPVALUE: {
                    uint16_t slot = readU16(frame);
                    if (slot >= frame.closure->upvalues.size()) vmError(span, "Upvalue slot out of bounds");
                    GcUpvalue* uv = frame.closure->upvalues[slot];
                    if (uv->isOpen) stack_[uv->stackIndex] = peek(0);
                    else uv->closed = peek(0);
                    break;
                }
                case OpCode::OP_CLOSE_UPVALUE: {
                    closeUpvalues(stack_.size() - 1);
                    pop();
                    break;
                }
                case OpCode::OP_ADD: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        int64_t a = stack_[stack_.size() - 2].asInt();
                        int64_t b = stack_[stack_.size() - 1].asInt();
                        int64_t out = 0;
                        if (vmAddOverflow(a, b, out)) vmError(span, "Integer addition overflow");
                        stack_[stack_.size() - 2].data = out;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("+", a, b, span)); break;
                }
                case OpCode::OP_SUB: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        int64_t a = stack_[stack_.size() - 2].asInt();
                        int64_t b = stack_[stack_.size() - 1].asInt();
                        int64_t out = 0;
                        if (vmSubOverflow(a, b, out)) vmError(span, "Integer subtraction overflow");
                        stack_[stack_.size() - 2].data = out;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("-", a, b, span)); break;
                }
                case OpCode::OP_MUL: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        int64_t a = stack_[stack_.size() - 2].asInt();
                        int64_t b = stack_[stack_.size() - 1].asInt();
                        int64_t out = 0;
                        if (vmMulOverflow(a, b, out)) vmError(span, "Integer multiplication overflow");
                        stack_[stack_.size() - 2].data = out;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("*", a, b, span)); break;
                }
                case OpCode::OP_DIV: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        int64_t a = stack_[stack_.size() - 2].asInt();
                        int64_t b = stack_[stack_.size() - 1].asInt();
                        if (b == 0) vmError(span, "Division by zero");
                        if (a == std::numeric_limits<int64_t>::min() && b == -1) vmError(span, "Integer division overflow");
                        stack_[stack_.size() - 2].data = a / b;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("/", a, b, span)); break;
                }
                case OpCode::OP_MOD: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        int64_t a = stack_[stack_.size() - 2].asInt();
                        int64_t b = stack_[stack_.size() - 1].asInt();
                        if (b == 0) vmError(span, "Modulo by zero");
                        if (a == std::numeric_limits<int64_t>::min() && b == -1) vmError(span, "Integer modulo overflow");
                        stack_[stack_.size() - 2].data = a % b;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("%", a, b, span)); break;
                }
                case OpCode::OP_EQ: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        bool eq = stack_[stack_.size() - 2].asInt() == stack_[stack_.size() - 1].asInt();
                        stack_[stack_.size() - 2].data = eq;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("==", a, b, span)); break;
                }
                case OpCode::OP_NEQ: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        bool neq = stack_[stack_.size() - 2].asInt() != stack_[stack_.size() - 1].asInt();
                        stack_[stack_.size() - 2].data = neq;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("!=", a, b, span)); break;
                }
                case OpCode::OP_LT: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        bool r = stack_[stack_.size() - 2].asInt() < stack_[stack_.size() - 1].asInt();
                        stack_[stack_.size() - 2].data = r;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("<", a, b, span)); break;
                }
                case OpCode::OP_LE: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        bool r = stack_[stack_.size() - 2].asInt() <= stack_[stack_.size() - 1].asInt();
                        stack_[stack_.size() - 2].data = r;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp("<=", a, b, span)); break;
                }
                case OpCode::OP_GT: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        bool r = stack_[stack_.size() - 2].asInt() > stack_[stack_.size() - 1].asInt();
                        stack_[stack_.size() - 2].data = r;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp(">", a, b, span)); break;
                }
                case OpCode::OP_GE: {
                    if (stack_.size() >= 2 && stack_[stack_.size() - 2].isInt() && stack_[stack_.size() - 1].isInt()) {
                        bool r = stack_[stack_.size() - 2].asInt() >= stack_[stack_.size() - 1].asInt();
                        stack_[stack_.size() - 2].data = r;
                        stack_.pop_back();
                        break;
                    }
                    Value b = pop(); Value a = pop(); push(applyBinOp(">=", a, b, span)); break;
                }
                case OpCode::OP_IN: { Value b = pop(); Value a = pop(); push(applyBinOp("in", a, b, span)); break; }
                case OpCode::OP_NEG: {
                    if (stack_.empty()) vmError(span, "VM operand stack underflow");
                    Value& top = stack_.back();
                    if (top.isInt()) {
                        if (top.asInt() == std::numeric_limits<int64_t>::min()) vmError(span, "Integer negation overflow");
                        top.data = -top.asInt();
                    } else if (top.isFloat()) {
                        top.data = -top.asFloat();
                    } else {
                        vmError(span, "Unary '-' requires a numeric operand");
                    }
                    break;
                }
                case OpCode::OP_POS: {
                    Value v = pop();
                    if (!v.isNumber()) vmError(span, "Unary '+' requires a numeric operand");
                    push(v);
                    break;
                }
                case OpCode::OP_NOT: {
                    push(Value(!pop().isTruthy()));
                    break;
                }
                case OpCode::OP_JUMP: {
                    uint16_t off = readU16(frame);
                    frame.ip += off;
                    break;
                }
                case OpCode::OP_JUMP_IF_FALSE: {
                    uint16_t off = readU16(frame);
                    if (!pop().isTruthy()) frame.ip += off;
                    break;
                }
                case OpCode::OP_JUMP_IF_FALSE_KEEP: {
                    uint16_t off = readU16(frame);
                    if (!peek(0).isTruthy()) frame.ip += off;
                    break;
                }
                case OpCode::OP_JUMP_IF_TRUE_KEEP: {
                    uint16_t off = readU16(frame);
                    if (peek(0).isTruthy()) frame.ip += off;
                    break;
                }
                case OpCode::OP_LOOP: {
                    uint16_t off = readU16(frame);
                    frame.ip -= off;
                    break;
                }
                case OpCode::OP_CLOSURE: {
                    uint16_t protoIdx = readU16(frame);
                    const BytecodeModule* mod = frame.closure->module;
                    if (!mod) vmError(span, "Frame closure missing owning bytecode module");
                    if (protoIdx >= mod->protos.size()) vmError(span, "Closure prototype index out of bounds");
                    const FunctionProto* p = &mod->protos[protoIdx];
                    GcClosure* cl = gc_.allocate<GcClosure>(p, mod, frame.closure->moduleEnv);
                    for (uint16_t i = 0; i < p->upvalueCount; ++i) {
                        bool isLocal = chunk.code[frame.ip++] != 0;
                        uint16_t idx = readU16(frame);
                        if (isLocal) {
                            size_t slot = frame.baseSlot + idx;
                            if (slot >= stack_.size()) vmError(span, "Closure local upvalue slot out of bounds");
                            cl->upvalues.push_back(captureUpvalue(slot));
                        } else {
                            if (idx >= frame.closure->upvalues.size()) {
                                vmError(span, "Closure parent upvalue index out of bounds");
                            }
                            cl->upvalues.push_back(frame.closure->upvalues[idx]);
                        }
                    }
                    push(Value(std::make_shared<VmClosureCallable>(this, cl)));
                    break;
                }
                case OpCode::OP_CALL: {
                    uint8_t argc = chunk.code[frame.ip++];
                    Value callee = peek(argc);
                    if (callee.isCallable()) {
                        if (auto* vc = dynamic_cast<VmClosureCallable*>(callee.asCallable().get())) {
                            callClosure(vc->rawClosure(), argc, span);
                        } else {
                            std::vector<Value> args(argc);
                            for (int i = argc - 1; i >= 0; --i) args[i] = pop();
                            Value calleeRoot = pop(); // callee
                            const CallablePtr& fn = calleeRoot.asCallable();
                            if (args.size() < fn->minArity() || args.size() > fn->maxArity()) {
                                vmError(span, "Function '" + fn->name() + "' arity mismatch");
                            }
                            nativeArgRoots_.push_back(args);
                            nativeArgRoots_.back().push_back(calleeRoot);
                            struct RootPop {
                                std::vector<std::vector<Value>>& r;
                                ~RootPop() { if (!r.empty()) r.pop_back(); }
                            } rootPop{nativeArgRoots_};
                            push(fn->call(bridgeInterp_, args, span));
                        }
                    } else if (callee.isStructType()) {
                        std::vector<Value> args(argc);
                        for (int i = argc - 1; i >= 0; --i) args[i] = pop();
                        pop();
                        const auto& st = callee.asStructType();
                        if (args.size() != st->fields.size()) {
                            vmError(span, "Struct '" + st->structName + "' constructor arity mismatch");
                        }
                        push(st->call(bridgeInterp_, args, span));
                    } else {
                        vmError(span, "Value of type '" + callee.typeName() + "' is not callable");
                    }
                    break;
                }
                case OpCode::OP_RETURN: {
                    Value retVal = pop();
                    size_t curFrameIdx = frames_.size() - 1;
                    bool deferredToFinally = false;
                    while (!tryStack_.empty() && tryStack_.back().frameIndex == curFrameIdx) {
                        VmTryHandler h = tryStack_.back();
                        tryStack_.pop_back();
                        if (h.finallyIp != 0xFFFF) {
                            closeUpvalues(h.stackDepth);
                            stack_.resize(h.stackDepth);
                            frame.pendingType = VmFrame::PendingExitType::RETURN;
                            frame.pendingValue = std::move(retVal);
                            frame.ip = h.finallyIp;
                            deferredToFinally = true;
                            break;
                        }
                    }
                    if (deferredToFinally) break;

                    if (callHook_ && frame.closure && frame.closure->proto) {
                        callHook_(frame.closure->proto->name, false);
                    }
                    size_t base = frame.baseSlot;
                    closeUpvalues(base);
                    frames_.pop_back();
                    stack_.resize(base);
                    push(std::move(retVal));
                    if (frames_.size() == targetFrameDepth) {
                        return pop();
                    }
                    break;
                }
                case OpCode::OP_BUILD_LIST: {
                    uint16_t count = readU16(frame);
                    if (stack_.size() < frame.baseSlot + count) vmError(span, "Stack underflow in OP_BUILD_LIST");
                    auto list = std::make_shared<std::vector<Value>>(count);
                    for (int i = static_cast<int>(count) - 1; i >= 0; --i) {
                        (*list)[static_cast<size_t>(i)] = pop();
                    }
                    push(Value(list));
                    break;
                }
                case OpCode::OP_BUILD_MAP: {
                    uint16_t count = readU16(frame);
                    if (stack_.size() < frame.baseSlot + static_cast<size_t>(count) * 2) {
                        vmError(span, "Stack underflow in OP_BUILD_MAP");
                    }
                    auto m = std::make_shared<MapData>();
                    std::vector<std::pair<Value, Value>> pairs(count);
                    for (int i = static_cast<int>(count) - 1; i >= 0; --i) {
                        Value v = pop();
                        Value k = pop();
                        pairs[static_cast<size_t>(i)] = {std::move(k), std::move(v)};
                    }
                    for (auto& kv : pairs) {
                        MapKey key;
                        if (!toMapKey(kv.first, key)) {
                            vmError(span, "Unhashable map key type '" + kv.first.typeName() + "'");
                        }
                        m->entries[std::move(key)] = std::move(kv.second);
                    }
                    push(Value(m));
                    break;
                }
                case OpCode::OP_GET_INDEX: {
                    Value idx = pop();
                    Value obj = pop();
                    if (obj.isMap()) {
                        MapKey key;
                        if (!toMapKey(idx, key)) vmError(span, "Unhashable map key");
                        auto it = obj.asMap()->entries.find(key);
                        if (it == obj.asMap()->entries.end()) vmError(span, "Key not found in map");
                        push(it->second);
                    } else if (obj.isList()) {
                        if (!idx.isInt()) vmError(span, "List index must be an integer");
                        int64_t i = idx.asInt();
                        const auto& vec = *obj.asList();
                        if (i < 0 || static_cast<size_t>(i) >= vec.size()) vmError(span, "List index out of bounds");
                        push(vec[static_cast<size_t>(i)]);
                    } else if (obj.isString()) {
                        if (!idx.isInt()) vmError(span, "String index must be an integer");
                        int64_t i = idx.asInt();
                        const auto& s = obj.asString();
                        if (i < 0 || static_cast<size_t>(i) >= s.size()) vmError(span, "String index out of bounds");
                        push(Value(std::string(1, s[static_cast<size_t>(i)])));
                    } else {
                        vmError(span, "Type '" + obj.typeName() + "' is not indexable");
                    }
                    break;
                }
                case OpCode::OP_SET_INDEX: {
                    Value val = pop();
                    Value idx = pop();
                    Value obj = pop();
                    if (obj.isList()) {
                        if (!idx.isInt()) vmError(span, "List index must be an integer");
                        int64_t i = idx.asInt();
                        auto& vec = *obj.asList();
                        if (i < 0 || static_cast<size_t>(i) >= vec.size()) vmError(span, "List index out of bounds");
                        if (wouldCreateContainerCycle(obj.asList().get(), val)) {
                            vmError(span, "Cyclic list reference is not allowed");
                        }
                        vec[static_cast<size_t>(i)] = val;
                        push(val);
                    } else if (obj.isMap()) {
                        MapKey key;
                        if (!toMapKey(idx, key)) vmError(span, "Unhashable map key");
                        if (wouldCreateContainerCycle(obj.asMap().get(), val)) {
                            vmError(span, "Cyclic map reference is not allowed");
                        }
                        obj.asMap()->entries[std::move(key)] = val;
                        push(val);
                    } else {
                        vmError(span, "Index assignment requires a list or map");
                    }
                    break;
                }
                case OpCode::OP_SLICE: {
                    uint8_t flags = chunk.code[frame.ip++];
                    Value endVal = (flags & 2) ? pop() : Value();
                    Value startVal = (flags & 1) ? pop() : Value();
                    Value obj = pop();
                    if (!obj.isList() && !obj.isString()) vmError(span, "Slice requires a list or string");
                    if ((flags & 1) && !startVal.isInt()) vmError(span, "Slice start must be an integer");
                    if ((flags & 2) && !endVal.isInt()) vmError(span, "Slice end must be an integer");
                    int64_t n = obj.isList() ? static_cast<int64_t>(obj.asList()->size())
                                             : static_cast<int64_t>(obj.asString().size());
                    int64_t start = (flags & 1) ? std::max<int64_t>(0, std::min(startVal.asInt(), n)) : 0;
                    int64_t end = (flags & 2) ? std::max<int64_t>(start, std::min(endVal.asInt(), n)) : n;
                    if (obj.isList()) {
                        const auto& src = *obj.asList();
                        push(Value(std::make_shared<std::vector<Value>>(src.begin() + start, src.begin() + end)));
                    } else {
                        push(Value(obj.asString().substr(static_cast<size_t>(start), static_cast<size_t>(end - start))));
                    }
                    break;
                }
                case OpCode::OP_GET_MEMBER: {
                    uint16_t nameIdx = readU16(frame);
                    const std::string& mem = chunk.constants[nameIdx].asString();
                    Value obj = pop();
                    if (obj.isStructInstance()) {
                        auto inst = obj.asStructInstance();
                        auto fit = inst->fields.find(mem);
                        if (fit != inst->fields.end()) {
                            push(fit->second);
                        } else {
                            auto mit = inst->type->methods.find(mem);
                            if (mit != inst->type->methods.end()) {
                                auto* vc = dynamic_cast<VmClosureCallable*>(mit->second.get());
                                if (vc) {
                                    GcClosure* bound = gc_.allocate<GcClosure>(
                                        vc->rawClosure()->proto,
                                        vc->rawClosure()->module,
                                        vc->rawClosure()->moduleEnv,
                                        inst);
                                    bound->upvalues = vc->rawClosure()->upvalues;
                                    push(Value(std::make_shared<VmClosureCallable>(this, bound)));
                                } else {
                                    push(mit->second);
                                }
                            } else {
                                vmError(span, "Struct has no member '" + mem + "'");
                            }
                        }
                    } else if (obj.isModule()) {
                        auto it = obj.asModule()->exports.find(mem);
                        if (it == obj.asModule()->exports.end()) vmError(span, "Module has no export '" + mem + "'");
                        push(it->second);
                    } else {
                        vmError(span, "Member access '.' requires a struct instance or module");
                    }
                    break;
                }
                case OpCode::OP_SET_MEMBER: {
                    uint16_t nameIdx = readU16(frame);
                    const std::string& mem = chunk.constants[nameIdx].asString();
                    Value val = pop();
                    Value obj = pop();
                    if (!obj.isStructInstance()) vmError(span, "Member assignment requires a struct instance");
                    auto inst = obj.asStructInstance();
                    auto it = inst->fields.find(mem);
                    if (it == inst->fields.end()) vmError(span, "Struct has no field '" + mem + "'");
                    if (wouldCreateContainerCycle(inst.get(), val)) vmError(span, "Cyclic struct reference not allowed");
                    it->second = val;
                    push(val);
                    break;
                }
                case OpCode::OP_STRUCT: {
                    uint16_t stIdx = readU16(frame);
                    const BytecodeModule* mod = frame.closure->module;
                    if (!mod) vmError(span, "Frame closure missing owning bytecode module");
                    if (stIdx >= mod->structs.size()) vmError(span, "Struct prototype index out of bounds");
                    const StructProto& sp = mod->structs[stIdx];
                    std::unordered_map<std::string, CallablePtr> methods;
                    for (const auto& m : sp.methods) {
                        GcClosure* cl = gc_.allocate<GcClosure>(&mod->protos[m.second], mod, frame.closure->moduleEnv);
                        methods[m.first] = std::make_shared<VmClosureCallable>(this, cl);
                    }
                    push(Value(std::make_shared<StructType>(sp.name, sp.fields, std::move(methods))));
                    break;
                }
                case OpCode::OP_PUSH_TRY: {
                    uint16_t catchIp = readU16(frame);
                    uint16_t finallyIp = readU16(frame);
                    tryStack_.push_back(VmTryHandler{frames_.size() - 1, stack_.size(), catchIp, finallyIp});
                    break;
                }
                case OpCode::OP_POP_TRY: {
                    if (!tryStack_.empty()) tryStack_.pop_back();
                    break;
                }
                case OpCode::OP_THROW: {
                    Value thrown = pop();
                    if (!handleThrownValue(thrown, span, targetFrameDepth)) {
                        if (targetFrameDepth > 0) {
                            throw VmThrownSignal{std::move(thrown), span};
                        }
                        vmError(span, "Uncaught exception: " + thrown.toString());
                    }
                    break;
                }
                case OpCode::OP_END_FINALLY: {
                    if (frame.pendingType == VmFrame::PendingExitType::RETURN) {
                        Value retVal = std::move(frame.pendingValue);
                        frame.pendingType = VmFrame::PendingExitType::NONE;
                        size_t curFrameIdx = frames_.size() - 1;
                        bool deferred = false;
                        while (!tryStack_.empty() && tryStack_.back().frameIndex == curFrameIdx) {
                            VmTryHandler h = tryStack_.back();
                            tryStack_.pop_back();
                            if (h.finallyIp != 0xFFFF) {
                                closeUpvalues(h.stackDepth);
                                stack_.resize(h.stackDepth);
                                frame.pendingType = VmFrame::PendingExitType::RETURN;
                                frame.pendingValue = std::move(retVal);
                                frame.ip = h.finallyIp;
                                deferred = true;
                                break;
                            }
                        }
                        if (!deferred) {
                            if (callHook_ && frame.closure && frame.closure->proto) {
                                callHook_(frame.closure->proto->name, false);
                            }
                            size_t base = frame.baseSlot;
                            closeUpvalues(base);
                            frames_.pop_back();
                            stack_.resize(base);
                            push(std::move(retVal));
                            if (frames_.size() == targetFrameDepth) {
                                return pop();
                            }
                        }
                    } else if (frame.pendingType == VmFrame::PendingExitType::THROW) {
                        Value thrown = std::move(frame.pendingValue);
                        frame.pendingType = VmFrame::PendingExitType::NONE;
                        if (!handleThrownValue(thrown, span, targetFrameDepth)) {
                            if (targetFrameDepth > 0) {
                                throw VmThrownSignal{std::move(thrown), span};
                            }
                            vmError(span, "Uncaught exception: " + thrown.toString());
                        }
                    }
                    break;
                }
                case OpCode::OP_SAY: {
                    std::cout << pop().toString() << "\n";
                    break;
                }
                case OpCode::OP_INTERP: {
                    uint16_t count = readU16(frame);
                    if (stack_.size() < frame.baseSlot + count) vmError(span, "Stack underflow in OP_INTERP");
                    std::vector<std::string> parts(count);
                    for (int i = static_cast<int>(count) - 1; i >= 0; --i) {
                        parts[static_cast<size_t>(i)] = pop().toString();
                    }
                    std::ostringstream oss;
                    for (const auto& p : parts) oss << p;
                    push(Value(oss.str()));
                    break;
                }
                case OpCode::OP_IMPORT: {
                    uint16_t pIdx = readU16(frame);
                    uint16_t aIdx = readU16(frame);
                    const std::string path = chunk.constants[pIdx].asString();
                    const std::string alias = chunk.constants[aIdx].asString();
                    Environment* env = frame.closure->moduleEnv ? frame.closure->moduleEnv.get() : bridgeInterp_.globals().get();
                    ModulePtr mod = loadVmModule(path, span.filename, span);
                    std::string bindName = alias.empty() ? ModuleLoader::defaultAliasFor(path) : alias;
                    env->define(bindName, Value(mod), true, span, true);
                    break;
                }
                case OpCode::OP_EXPORT: {
                    uint16_t nameIdx = readU16(frame);
                    const std::string& name = chunk.constants[nameIdx].asString();
                    if (currentModule_) {
                        Environment* env = frame.closure->moduleEnv ? frame.closure->moduleEnv.get() : bridgeInterp_.globals().get();
                        currentModule_->exports[name] = env->get(name, span);
                    }
                    break;
                }
            }
        } catch (const VmThrownSignal& sig) {
            if (!handleThrownValue(sig.value, sig.span, targetFrameDepth)) {
                if (targetFrameDepth > 0) {
                    throw;
                }
                vmError(sig.span, "Uncaught exception: " + sig.value.toString());
            }
        } catch (const DragonError& err) {
            if (err.category() == ErrorCategory::Runtime && !tryStack_.empty()) {
                auto m = std::make_shared<MapData>();
                m->entries[std::string("type")] = Value("runtime");
                m->entries[std::string("message")] = Value(std::string(err.what()));
                m->entries[std::string("line")] = Value(static_cast<int64_t>(err.span().line));
                if (!handleThrownValue(Value(m), span, targetFrameDepth)) {
                    throw;
                }
            } else {
                throw;
            }
        }
    }

    return Value();
}

} // namespace dragon
