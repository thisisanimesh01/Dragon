#include "interpreter.h"

#include "builtins.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <sstream>
#include <unordered_set>

namespace dragon {

namespace {

struct ReturnSignal {
    Value value;
};

struct BreakSignal {};
struct ContinueSignal {};

struct ThrowSignal {
    Value value;
};

class EnvGuard {
public:
    EnvGuard(std::shared_ptr<Environment>& slot, std::shared_ptr<Environment> next)
        : slot_(slot), saved_(slot) {
        slot_ = std::move(next);
    }
    ~EnvGuard() {
        slot_ = std::move(saved_);
    }
    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;
private:
    std::shared_ptr<Environment>& slot_;
    std::shared_ptr<Environment> saved_;
};

class CallFrameGuard {
public:
    CallFrameGuard(std::vector<std::string>& stack, std::string frame)
        : stack_(stack) {
        stack_.push_back(std::move(frame));
    }
    ~CallFrameGuard() {
        if (!stack_.empty()) {
            stack_.pop_back();
        }
    }
    CallFrameGuard(const CallFrameGuard&) = delete;
    CallFrameGuard& operator=(const CallFrameGuard&) = delete;
private:
    std::vector<std::string>& stack_;
};

bool checkAddOverflow(int64_t a, int64_t b, int64_t& out) {
    if ((b > 0 && a > std::numeric_limits<int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<int64_t>::min() - b)) {
        return true;
    }
    out = a + b;
    return false;
}

bool checkSubOverflow(int64_t a, int64_t b, int64_t& out) {
    if ((b < 0 && a > std::numeric_limits<int64_t>::max() + b) ||
        (b > 0 && a < std::numeric_limits<int64_t>::min() + b)) {
        return true;
    }
    out = a - b;
    return false;
}

bool checkMulOverflow(int64_t a, int64_t b, int64_t& out) {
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

class UserFunction : public Callable {
public:
    UserFunction(std::string name,
                 std::vector<ParamSpec> params,
                 std::shared_ptr<BlockStmt> body,
                 std::shared_ptr<Environment> closure,
                 StructInstancePtr boundThis = nullptr)
        : name_(std::move(name)),
          params_(std::move(params)),
          body_(std::move(body)),
          closure_(std::move(closure)),
          boundThis_(std::move(boundThis)) {
        hasVariadic_ = !params_.empty() && params_.back().isVariadic;
        minArity_ = 0;
        for (const auto& p : params_) {
            if (!p.isVariadic && !p.defaultValue) {
                minArity_++;
            }
        }
        maxArity_ = hasVariadic_ ? std::numeric_limits<size_t>::max() : params_.size();
    }

    std::string name() const override { return name_; }
    size_t minArity() const override { return minArity_; }
    size_t maxArity() const override { return maxArity_; }
    const std::shared_ptr<Environment>& closure() const { return closure_; }

    CallablePtr bindThis(StructInstancePtr inst) const {
        return std::make_shared<UserFunction>(name_, params_, body_, closure_, std::move(inst));
    }

    Value call(Interpreter& interpreter,
               const std::vector<Value>& args,
               const SourceSpan& callSpan) override {
        if (interpreter.callStack_.size() >= interpreter.config_.maxCallDepth) {
            interpreter.runtimeError(
                callSpan,
                "Maximum call stack depth (" + std::to_string(interpreter.config_.maxCallDepth) + ") exceeded");
        }

        CallFrameGuard frameGuard(interpreter.callStack_,
                                  name_ + " (" + callSpan.filename + ":" + std::to_string(callSpan.line) + ")");
        auto fnEnv = interpreter.createEnv(closure_);
        if (boundThis_) {
            fnEnv->define("this", Value(boundThis_), false, callSpan, true);
        }

        size_t regularCount = hasVariadic_ ? params_.size() - 1 : params_.size();
        for (size_t i = 0; i < regularCount; ++i) {
            Value argVal;
            if (i < args.size()) {
                argVal = args[i];
            } else if (params_[i].defaultValue) {
                EnvGuard defaultEnvGuard(interpreter.env_, closure_);
                argVal = interpreter.evalExpr(params_[i].defaultValue.get());
            }
            fnEnv->define(params_[i].name, std::move(argVal), false, callSpan);
        }

        if (hasVariadic_) {
            auto rest = std::make_shared<std::vector<Value>>();
            for (size_t i = regularCount; i < args.size(); ++i) {
                rest->push_back(args[i]);
            }
            fnEnv->define(params_.back().name, Value(rest), false, callSpan);
        }

        try {
            interpreter.executeBlock(body_.get(), fnEnv);
        } catch (ReturnSignal& ret) {
            return ret.value;
        }
        return Value(std::monostate{});
    }

private:
    std::string name_;
    std::vector<ParamSpec> params_;
    std::shared_ptr<BlockStmt> body_;
    std::shared_ptr<Environment> closure_;
    StructInstancePtr boundThis_;
    bool hasVariadic_ = false;
    size_t minArity_ = 0;
    size_t maxArity_ = 0;
};

Interpreter::Interpreter(RuntimeConfig config)
    : config_(std::move(config)),
      globals_(std::make_shared<Environment>()),
      env_(globals_),
      moduleLoader_(config_.sandboxRoot, config_.modulePaths) {
    allEnvs_.push_back(globals_);
    registerStdlib(globals_);
}

Interpreter::~Interpreter() {
    for (auto& weakEnv : allEnvs_) {
        if (auto env = weakEnv.lock()) {
            env->clear();
        }
    }
}

std::shared_ptr<Environment> Interpreter::createEnv(std::shared_ptr<Environment> parent) {
    auto env = std::make_shared<Environment>(std::move(parent));
    allEnvs_.push_back(env);
    if (allEnvs_.size() >= nextPruneSize_) {
        pruneExpiredEnvs();
    }
    return env;
}

void Interpreter::pruneExpiredEnvs() {
    allEnvs_.erase(
        std::remove_if(allEnvs_.begin(), allEnvs_.end(),
                       [](const std::weak_ptr<Environment>& w) { return w.expired(); }),
        allEnvs_.end());
    nextPruneSize_ = std::max<size_t>(1024, allEnvs_.size() * 2);
}

void Interpreter::collectUnreachableCycles() {
    if (!callStack_.empty() || env_ != globals_) {
        return;
    }
    std::unordered_set<const Environment*> reachable;
    std::vector<const Environment*> worklist;
    std::unordered_set<const void*> visitedContainers;

    auto markEnv = [&](const Environment* e) {
        while (e && reachable.insert(e).second) {
            worklist.push_back(e);
            e = e->parent().get();
        }
    };

    auto scanValue = [&](auto& self, const Value& v) -> void {
        if (v.isCallable()) {
            if (auto* uf = dynamic_cast<const UserFunction*>(v.asCallable().get())) {
                markEnv(uf->closure().get());
            }
        } else if (v.isList()) {
            const void* ptr = v.asList().get();
            if (visitedContainers.insert(ptr).second) {
                for (const auto& elem : *v.asList()) {
                    self(self, elem);
                }
            }
        } else if (v.isMap()) {
            const void* ptr = v.asMap().get();
            if (visitedContainers.insert(ptr).second) {
                for (const auto& kv : v.asMap()->entries) {
                    self(self, kv.second);
                }
            }
        } else if (v.isStructInstance()) {
            const void* ptr = v.asStructInstance().get();
            if (visitedContainers.insert(ptr).second) {
                for (const auto& kv : v.asStructInstance()->fields) {
                    self(self, kv.second);
                }
            }
        }
    };

    markEnv(globals_.get());
    while (!worklist.empty()) {
        const Environment* cur = worklist.back();
        worklist.pop_back();
        for (const auto& kv : cur->values()) {
            scanValue(scanValue, kv.second);
        }
    }

    for (auto& w : allEnvs_) {
        if (auto e = w.lock()) {
            if (reachable.find(e.get()) == reachable.end()) {
                e->clear();
            }
        }
    }
    pruneExpiredEnvs();
    nextCycleCollectSize_ = std::max<size_t>(2048, allEnvs_.size() * 2);
}

void Interpreter::runtimeError(const SourceSpan& span, const std::string& message) {
    throw DragonError(ErrorCategory::Runtime, span, message, callStack_);
}

void Interpreter::countStep(const SourceSpan& span) {
    if (config_.cancelFlag && config_.cancelFlag->load(std::memory_order_relaxed)) {
        runtimeError(span, "Task cancelled");
    }
    steps_++;
    if (config_.maxSteps > 0 && steps_ > config_.maxSteps) {
        runtimeError(span, "Execution step budget (" + std::to_string(config_.maxSteps) + ") exceeded");
    }
}

void Interpreter::execute(const Program& program, bool allowGlobalRedefine) {
    try {
        for (const auto& stmt : program.statements) {
            executeStmt(stmt.get(), allowGlobalRedefine);
            if (allEnvs_.size() >= nextCycleCollectSize_ && callStack_.empty()) {
                collectUnreachableCycles();
            }
        }
    } catch (ThrowSignal& sig) {
        SourceSpan span = program.statements.empty() ? SourceSpan{} : program.statements.back()->span;
        runtimeError(span, "Uncaught exception: " + sig.value.toString());
    }
    if (allEnvs_.size() >= nextPruneSize_ && callStack_.empty()) {
        collectUnreachableCycles();
    }
}

void Interpreter::executeModule(const Program& program, const ModulePtr& mod) {
    auto modEnv = createEnv(globals_);
    EnvGuard envGuard(env_, modEnv);
    ModulePtr prevMod = currentModule_;
    currentModule_ = mod;
    try {
        for (const auto& stmt : program.statements) {
            executeStmt(stmt.get(), false);
        }
        currentModule_ = prevMod;
    } catch (...) {
        currentModule_ = prevMod;
        throw;
    }
}

Value Interpreter::evaluateExpression(const Expr* expr) {
    try {
        return evalExpr(expr);
    } catch (ThrowSignal& sig) {
        runtimeError(expr ? expr->span : SourceSpan{}, "Uncaught exception: " + sig.value.toString());
    }
}

void Interpreter::executeBlock(const BlockStmt* block, const std::shared_ptr<Environment>& blockEnv) {
    EnvGuard guard(env_, blockEnv);
    for (const auto& stmt : block->statements) {
        executeStmt(stmt.get(), false);
    }
}

void Interpreter::executeStmt(const Stmt* stmt, bool allowRedefine) {
    if (!stmt) return;
    countStep(stmt->span);

    if (auto* letStmt = dynamic_cast<const LetStmt*>(stmt)) {
        Value val = evalExpr(letStmt->initializer.get());
        try {
            env_->define(letStmt->name, std::move(val), allowRedefine, letStmt->span, letStmt->isConst);
        } catch (const DragonError& err) {
            runtimeError(err.span(), err.what());
        }
    } else if (auto* sayStmt = dynamic_cast<const SayStmt*>(stmt)) {
        Value val = evalExpr(sayStmt->expr.get());
        std::cout << val.toString() << "\n";
    } else if (auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
        evalExpr(exprStmt->expr.get());
    } else if (auto* blockStmt = dynamic_cast<const BlockStmt*>(stmt)) {
        auto childEnv = createEnv(env_);
        executeBlock(blockStmt, childEnv);
    } else if (auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
        Value cond = evalExpr(ifStmt->condition.get());
        if (cond.isTruthy()) {
            auto childEnv = createEnv(env_);
            executeBlock(ifStmt->thenBranch.get(), childEnv);
        } else if (ifStmt->elseBranch) {
            executeStmt(ifStmt->elseBranch.get(), false);
        }
    } else if (auto* whileStmt = dynamic_cast<const WhileStmt*>(stmt)) {
        while (evalExpr(whileStmt->condition.get()).isTruthy()) {
            countStep(whileStmt->span);
            auto loopEnv = createEnv(env_);
            try {
                executeBlock(whileStmt->body.get(), loopEnv);
            } catch (BreakSignal&) {
                break;
            } catch (ContinueSignal&) {
                continue;
            }
        }
    } else if (auto* forStmt = dynamic_cast<const ForStmt*>(stmt)) {
        Value iterVal = evalExpr(forStmt->iterable.get());
        if (iterVal.isList()) {
            auto listCopy = *iterVal.asList();
            for (const auto& item : listCopy) {
                countStep(forStmt->span);
                auto loopEnv = createEnv(env_);
                loopEnv->define(forStmt->varName, item, true, forStmt->span);
                try {
                    executeBlock(forStmt->body.get(), loopEnv);
                } catch (BreakSignal&) {
                    break;
                } catch (ContinueSignal&) {
                    continue;
                }
            }
        } else if (iterVal.isString()) {
            std::string s = iterVal.asString();
            for (char ch : s) {
                countStep(forStmt->span);
                auto loopEnv = createEnv(env_);
                loopEnv->define(forStmt->varName, Value(std::string(1, ch)), true, forStmt->span);
                try {
                    executeBlock(forStmt->body.get(), loopEnv);
                } catch (BreakSignal&) {
                    break;
                } catch (ContinueSignal&) {
                    continue;
                }
            }
        } else if (iterVal.isMap()) {
            std::vector<Value> keys;
            keys.reserve(iterVal.asMap()->entries.size());
            for (const auto& kv : iterVal.asMap()->entries) {
                keys.push_back(mapKeyToValue(kv.first));
            }
            for (const auto& k : keys) {
                countStep(forStmt->span);
                auto loopEnv = createEnv(env_);
                loopEnv->define(forStmt->varName, k, true, forStmt->span);
                try {
                    executeBlock(forStmt->body.get(), loopEnv);
                } catch (BreakSignal&) {
                    break;
                } catch (ContinueSignal&) {
                    continue;
                }
            }
        } else {
            runtimeError(forStmt->iterable->span,
                         "for-loop iterable must be a list, map, or string, got " + iterVal.typeName());
        }
    } else if (auto* defStmt = dynamic_cast<const DefStmt*>(stmt)) {
        auto fn = std::make_shared<UserFunction>(defStmt->name, defStmt->params, defStmt->body, env_);
        try {
            env_->define(defStmt->name, Value(fn), allowRedefine, defStmt->span);
        } catch (const DragonError& err) {
            runtimeError(err.span(), err.what());
        }
    } else if (auto* structStmt = dynamic_cast<const StructStmt*>(stmt)) {
        std::unordered_map<std::string, CallablePtr> methods;
        for (const auto& m : structStmt->methods) {
            methods[m->name] = std::make_shared<UserFunction>(m->name, m->params, m->body, env_);
        }
        auto st = std::make_shared<StructType>(structStmt->name, structStmt->fields, std::move(methods));
        try {
            env_->define(structStmt->name, Value(st), allowRedefine, structStmt->span);
        } catch (const DragonError& err) {
            runtimeError(err.span(), err.what());
        }
    } else if (auto* retStmt = dynamic_cast<const ReturnStmt*>(stmt)) {
        Value val;
        if (retStmt->value) {
            val = evalExpr(retStmt->value.get());
        }
        throw ReturnSignal{std::move(val)};
    } else if (dynamic_cast<const BreakStmt*>(stmt)) {
        throw BreakSignal{};
    } else if (dynamic_cast<const ContinueStmt*>(stmt)) {
        throw ContinueSignal{};
    } else if (auto* throwStmt = dynamic_cast<const ThrowStmt*>(stmt)) {
        Value val = evalExpr(throwStmt->value.get());
        throw ThrowSignal{std::move(val)};
    } else if (auto* tryStmt = dynamic_cast<const TryStmt*>(stmt)) {
        auto runFinally = [&]() {
            if (tryStmt->finallyBlock) {
                auto finEnv = createEnv(env_);
                executeBlock(tryStmt->finallyBlock.get(), finEnv);
            }
        };

        auto makeRuntimeErrMap = [](const DragonError& err) -> Value {
            auto m = std::make_shared<MapData>();
            m->entries[std::string("type")] = Value("runtime");
            m->entries[std::string("message")] = Value(std::string(err.what()));
            m->entries[std::string("line")] = Value(static_cast<int64_t>(err.span().line));
            return Value(m);
        };

        try {
            auto tryEnv = createEnv(env_);
            executeBlock(tryStmt->tryBlock.get(), tryEnv);
        } catch (ThrowSignal& sig) {
            if (tryStmt->catchBlock) {
                auto catchEnv = createEnv(env_);
                if (!tryStmt->catchVar.empty()) {
                    catchEnv->define(tryStmt->catchVar, sig.value, true, tryStmt->catchBlock->span);
                }
                try {
                    executeBlock(tryStmt->catchBlock.get(), catchEnv);
                } catch (...) {
                    runFinally();
                    throw;
                }
            } else {
                runFinally();
                throw;
            }
        } catch (const DragonError& err) {
            if (tryStmt->catchBlock && err.category() == ErrorCategory::Runtime) {
                auto catchEnv = createEnv(env_);
                if (!tryStmt->catchVar.empty()) {
                    catchEnv->define(tryStmt->catchVar, makeRuntimeErrMap(err), true, tryStmt->catchBlock->span);
                }
                try {
                    executeBlock(tryStmt->catchBlock.get(), catchEnv);
                } catch (...) {
                    runFinally();
                    throw;
                }
            } else {
                runFinally();
                throw;
            }
        } catch (...) {
            runFinally();
            throw;
        }
        runFinally();
    } else if (auto* impStmt = dynamic_cast<const ImportStmt*>(stmt)) {
        ModulePtr mod = moduleLoader_.loadModule(*this, impStmt->path, impStmt->span.filename, impStmt->span);
        std::string bindName = impStmt->alias.empty()
                                   ? ModuleLoader::defaultAliasFor(impStmt->path)
                                   : impStmt->alias;
        env_->define(bindName, Value(mod), allowRedefine, impStmt->span, true);
    } else if (auto* expStmt = dynamic_cast<const ExportStmt*>(stmt)) {
        if (expStmt->decl) {
            executeStmt(expStmt->decl.get(), allowRedefine);
        }
        Value exportedVal = env_->get(expStmt->symbolName, expStmt->span);
        if (currentModule_) {
            currentModule_->exports[expStmt->symbolName] = exportedVal;
        }
    }
}

Value Interpreter::evalExpr(const Expr* expr) {
    if (!expr) return Value();
    countStep(expr->span);

    if (auto* lit = dynamic_cast<const LiteralExpr*>(expr)) {
        if (std::holds_alternative<std::monostate>(lit->value)) return Value();
        if (auto* iv = std::get_if<int64_t>(&lit->value)) return Value(*iv);
        if (auto* dv = std::get_if<double>(&lit->value)) return Value(*dv);
        if (auto* bv = std::get_if<bool>(&lit->value)) return Value(*bv);
        if (auto* sv = std::get_if<std::string>(&lit->value)) return Value(*sv);
    } else if (auto* id = dynamic_cast<const IdentifierExpr*>(expr)) {
        try {
            return env_->get(id->name, id->span);
        } catch (const DragonError& err) {
            runtimeError(err.span(), err.what());
        }
    } else if (auto* th = dynamic_cast<const ThisExpr*>(expr)) {
        try {
            return env_->get("this", th->span);
        } catch (const DragonError&) {
            runtimeError(th->span, "'this' can only be used inside a struct method");
        }
    } else if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        return evalUnary(un);
    } else if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        return evalBinary(bin);
    } else if (auto* log = dynamic_cast<const LogicalExpr*>(expr)) {
        return evalLogical(log);
    } else if (auto* grp = dynamic_cast<const GroupingExpr*>(expr)) {
        return evalExpr(grp->inner.get());
    } else if (auto* assign = dynamic_cast<const AssignExpr*>(expr)) {
        return evalAssign(assign);
    } else if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
        return evalCall(call);
    } else if (auto* list = dynamic_cast<const ListExpr*>(expr)) {
        auto elems = std::make_shared<std::vector<Value>>();
        elems->reserve(list->elements.size());
        for (const auto& elemExpr : list->elements) {
            elems->push_back(evalExpr(elemExpr.get()));
        }
        return Value(elems);
    } else if (auto* map = dynamic_cast<const MapExpr*>(expr)) {
        auto m = std::make_shared<MapData>();
        for (const auto& kv : map->entries) {
            Value k = evalExpr(kv.first.get());
            MapKey key;
            if (!toMapKey(k, key)) {
                runtimeError(kv.first->span, "Unhashable map key type '" + k.typeName() + "'");
            }
            m->entries[std::move(key)] = evalExpr(kv.second.get());
        }
        return Value(m);
    } else if (auto* idx = dynamic_cast<const IndexExpr*>(expr)) {
        return evalIndex(idx);
    } else if (auto* sl = dynamic_cast<const SliceExpr*>(expr)) {
        return evalSlice(sl);
    } else if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        return evalMember(mem);
    } else if (auto* fn = dynamic_cast<const FnExpr*>(expr)) {
        auto callable = std::make_shared<UserFunction>("<lambda>", fn->params, fn->body, env_);
        return Value(callable);
    } else if (auto* interp = dynamic_cast<const InterpStringExpr*>(expr)) {
        std::ostringstream oss;
        for (size_t i = 0; i < interp->exprs.size(); ++i) {
            oss << interp->literals[i];
            oss << evalExpr(interp->exprs[i].get()).toString();
        }
        oss << interp->literals.back();
        return Value(oss.str());
    }

    runtimeError(expr->span, "Unknown expression node");
}

Value Interpreter::evalUnary(const UnaryExpr* expr) {
    Value rhs = evalExpr(expr->operand.get());
    if (expr->op == "!") {
        return Value(!rhs.isTruthy());
    }
    if (expr->op == "-") {
        if (rhs.isInt()) {
            int64_t v = rhs.asInt();
            if (v == std::numeric_limits<int64_t>::min()) {
                runtimeError(expr->span, "Integer negation overflow");
            }
            return Value(-v);
        }
        if (rhs.isFloat()) {
            return Value(-rhs.asFloat());
        }
        runtimeError(expr->span, "Unary '-' requires a numeric operand, got " + rhs.typeName());
    }
    if (expr->op == "+") {
        if (rhs.isNumber()) {
            return rhs;
        }
        runtimeError(expr->span, "Unary '+' requires a numeric operand, got " + rhs.typeName());
    }
    runtimeError(expr->span, "Unknown unary operator '" + expr->op + "'");
}

Value Interpreter::applyBinaryOp(const std::string& op,
                                   const Value& left,
                                   const Value& right,
                                   const SourceSpan& span) {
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
            if (!left.isString()) {
                runtimeError(span, "Left operand of 'in' for string must be a string");
            }
            return Value(right.asString().find(left.asString()) != std::string::npos);
        }
        if (right.isMap()) {
            MapKey key;
            if (!toMapKey(left, key)) return Value(false);
            return Value(right.asMap()->entries.find(key) != right.asMap()->entries.end());
        }
        runtimeError(span, "Right operand of 'in' must be a list, map, or string, got " + right.typeName());
    }

    if (op == "+" && left.isString() && right.isString()) {
        return Value(left.asString() + right.asString());
    }
    if (op == "+" && left.isList() && right.isList()) {
        auto combined = std::make_shared<std::vector<Value>>(*left.asList());
        combined->insert(combined->end(), right.asList()->begin(), right.asList()->end());
        return Value(combined);
    }

    if (left.isString() && right.isString() &&
        (op == "<" || op == "<=" || op == ">" || op == ">=")) {
        if (op == "<") return Value(left.asString() < right.asString());
        if (op == "<=") return Value(left.asString() <= right.asString());
        if (op == ">") return Value(left.asString() > right.asString());
        return Value(left.asString() >= right.asString());
    }

    if (left.isInt() && right.isInt()) {
        int64_t a = left.asInt();
        int64_t b = right.asInt();
        int64_t out = 0;

        if (op == "+") {
            if (checkAddOverflow(a, b, out)) runtimeError(span, "Integer addition overflow");
            return Value(out);
        }
        if (op == "-") {
            if (checkSubOverflow(a, b, out)) runtimeError(span, "Integer subtraction overflow");
            return Value(out);
        }
        if (op == "*") {
            if (checkMulOverflow(a, b, out)) runtimeError(span, "Integer multiplication overflow");
            return Value(out);
        }
        if (op == "/") {
            if (b == 0) runtimeError(span, "Division by zero");
            if (a == std::numeric_limits<int64_t>::min() && b == -1) {
                runtimeError(span, "Integer division overflow");
            }
            return Value(a / b);
        }
        if (op == "%") {
            if (b == 0) runtimeError(span, "Modulo by zero");
            if (a == std::numeric_limits<int64_t>::min() && b == -1) {
                runtimeError(span, "Integer modulo overflow");
            }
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
        double a = left.toDouble();
        double b = right.toDouble();
        if (op == "+") return Value(a + b);
        if (op == "-") return Value(a - b);
        if (op == "*") return Value(a * b);
        if (op == "/") {
            if (b == 0.0) runtimeError(span, "Division by zero");
            return Value(a / b);
        }
        if (op == "%") {
            runtimeError(span, "Modulo '%' requires integer operands");
        }
    }

    runtimeError(span,
                 "Invalid operands for '" + op + "': " + left.typeName() + " and " + right.typeName());
}

Value Interpreter::evalBinary(const BinaryExpr* expr) {
    Value left = evalExpr(expr->left.get());
    Value right = evalExpr(expr->right.get());
    return applyBinaryOp(expr->op, left, right, expr->span);
}

Value Interpreter::evalLogical(const LogicalExpr* expr) {
    Value left = evalExpr(expr->left.get());
    if (expr->op == "&&") {
        if (!left.isTruthy()) {
            return Value(false);
        }
        return Value(evalExpr(expr->right.get()).isTruthy());
    }
    if (expr->op == "||") {
        if (left.isTruthy()) {
            return Value(true);
        }
        return Value(evalExpr(expr->right.get()).isTruthy());
    }
    runtimeError(expr->span, "Unknown logical operator '" + expr->op + "'");
}

Value Interpreter::evalAssign(const AssignExpr* expr) {
    auto computeNewVal = [&](const Value& currentVal, const Value& rhsVal) -> Value {
        if (expr->op == "=") return rhsVal;
        std::string binOp = expr->op.substr(0, 1); // +, -, *, /, %
        return applyBinaryOp(binOp, currentVal, rhsVal, expr->span);
    };

    if (auto* id = dynamic_cast<const IdentifierExpr*>(expr->target.get())) {
        Value rhs = evalExpr(expr->value.get());
        Value newVal = rhs;
        if (expr->op != "=") {
            Value cur = env_->get(id->name, id->span);
            newVal = computeNewVal(cur, rhs);
        }
        try {
            env_->assign(id->name, newVal, expr->span);
        } catch (const DragonError& err) {
            runtimeError(err.span(), err.what());
        }
        return newVal;
    }

    if (auto* idxExpr = dynamic_cast<const IndexExpr*>(expr->target.get())) {
        Value obj = evalExpr(idxExpr->object.get());
        Value idx = evalExpr(idxExpr->index.get());
        Value rhs = evalExpr(expr->value.get());

        if (obj.isList()) {
            if (!idx.isInt()) {
                runtimeError(idxExpr->index->span, "List index must be an integer, got " + idx.typeName());
            }
            int64_t i = idx.asInt();
            auto& vec = *obj.asList();
            if (i < 0 || static_cast<size_t>(i) >= vec.size()) {
                runtimeError(idxExpr->span,
                             "List index " + std::to_string(i) + " out of bounds for length " + std::to_string(vec.size()));
            }
            Value newVal = (expr->op == "=") ? rhs : computeNewVal(vec[static_cast<size_t>(i)], rhs);
            if (wouldCreateContainerCycle(obj.asList().get(), newVal)) {
                runtimeError(idxExpr->span, "Cyclic list reference is not allowed in index assignment");
            }
            vec[static_cast<size_t>(i)] = newVal;
            return newVal;
        }

        if (obj.isMap()) {
            MapKey key;
            if (!toMapKey(idx, key)) {
                runtimeError(idxExpr->index->span, "Unhashable map key type '" + idx.typeName() + "'");
            }
            auto& entries = obj.asMap()->entries;
            Value newVal = rhs;
            if (expr->op != "=") {
                auto it = entries.find(key);
                if (it == entries.end()) {
                    runtimeError(idxExpr->span, "Key not found in map for compound assignment");
                }
                newVal = computeNewVal(it->second, rhs);
            }
            if (wouldCreateContainerCycle(obj.asMap().get(), newVal)) {
                runtimeError(idxExpr->span, "Cyclic map reference is not allowed");
            }
            entries[std::move(key)] = newVal;
            return newVal;
        }

        runtimeError(idxExpr->span, "Index assignment requires a list or map, got " + obj.typeName());
    }

    if (auto* memExpr = dynamic_cast<const MemberExpr*>(expr->target.get())) {
        Value obj = evalExpr(memExpr->object.get());
        Value rhs = evalExpr(expr->value.get());
        if (!obj.isStructInstance()) {
            runtimeError(memExpr->span, "Member assignment requires a struct instance, got " + obj.typeName());
        }
        auto inst = obj.asStructInstance();
        auto it = inst->fields.find(memExpr->member);
        if (it == inst->fields.end()) {
            runtimeError(memExpr->span,
                         "Struct '" + inst->type->structName + "' has no field '" + memExpr->member + "'");
        }
        Value newVal = (expr->op == "=") ? rhs : computeNewVal(it->second, rhs);
        if (wouldCreateContainerCycle(inst.get(), newVal)) {
            runtimeError(memExpr->span, "Cyclic struct reference is not allowed");
        }
        it->second = newVal;
        return newVal;
    }

    runtimeError(expr->span, "Invalid assignment target");
}

Value Interpreter::evalCall(const CallExpr* expr) {
    Value calleeVal = evalExpr(expr->callee.get());
    CallablePtr fn;
    if (calleeVal.isCallable()) {
        fn = calleeVal.asCallable();
    } else if (calleeVal.isStructType()) {
        fn = std::static_pointer_cast<Callable>(calleeVal.asStructType());
    } else {
        runtimeError(expr->span, "Value of type '" + calleeVal.typeName() + "' is not callable");
    }

    std::vector<Value> args;
    args.reserve(expr->args.size());
    for (const auto& argExpr : expr->args) {
        args.push_back(evalExpr(argExpr.get()));
    }

    if (args.size() < fn->minArity() || args.size() > fn->maxArity()) {
        std::string expected;
        if (fn->maxArity() == std::numeric_limits<size_t>::max()) {
            expected = "at least " + std::to_string(fn->minArity());
        } else if (fn->minArity() == fn->maxArity()) {
            expected = std::to_string(fn->minArity());
        } else {
            expected = std::to_string(fn->minArity()) + ".." + std::to_string(fn->maxArity());
        }
        runtimeError(expr->span,
                     "Function '" + fn->name() + "' expected " + expected +
                     " argument(s), got " + std::to_string(args.size()));
    }

    return fn->call(*this, args, expr->span);
}

Value Interpreter::evalIndex(const IndexExpr* expr) {
    Value obj = evalExpr(expr->object.get());
    Value idx = evalExpr(expr->index.get());

    if (obj.isMap()) {
        MapKey key;
        if (!toMapKey(idx, key)) {
            runtimeError(expr->index->span, "Unhashable map key type '" + idx.typeName() + "'");
        }
        const auto& entries = obj.asMap()->entries;
        auto it = entries.find(key);
        if (it == entries.end()) {
            runtimeError(expr->span, "Key not found in map: " + idx.toString());
        }
        return it->second;
    }

    if (!idx.isInt()) {
        runtimeError(expr->index->span, "Index must be an integer, got " + idx.typeName());
    }
    int64_t i = idx.asInt();

    if (obj.isList()) {
        const auto& vec = *obj.asList();
        if (i < 0 || static_cast<size_t>(i) >= vec.size()) {
            runtimeError(expr->span,
                         "List index " + std::to_string(i) + " out of bounds for length " + std::to_string(vec.size()));
        }
        return vec[static_cast<size_t>(i)];
    }

    if (obj.isString()) {
        const std::string& s = obj.asString();
        if (i < 0 || static_cast<size_t>(i) >= s.size()) {
            runtimeError(expr->span,
                         "String index " + std::to_string(i) + " out of bounds for length " + std::to_string(s.size()));
        }
        return Value(std::string(1, s[static_cast<size_t>(i)]));
    }

    runtimeError(expr->span, "Type '" + obj.typeName() + "' is not indexable");
}

Value Interpreter::evalSlice(const SliceExpr* expr) {
    Value obj = evalExpr(expr->object.get());
    if (!obj.isList() && !obj.isString()) {
        runtimeError(expr->span, "Slice requires a list or string, got " + obj.typeName());
    }

    int64_t n = obj.isList() ? static_cast<int64_t>(obj.asList()->size())
                             : static_cast<int64_t>(obj.asString().size());
    int64_t start = 0;
    int64_t end = n;

    if (expr->start) {
        Value st = evalExpr(expr->start.get());
        if (!st.isInt()) runtimeError(expr->start->span, "Slice start must be an integer");
        start = std::max<int64_t>(0, std::min(st.asInt(), n));
    }
    if (expr->end) {
        Value en = evalExpr(expr->end.get());
        if (!en.isInt()) runtimeError(expr->end->span, "Slice end must be an integer");
        end = std::max<int64_t>(start, std::min(en.asInt(), n));
    } else {
        end = std::max<int64_t>(start, n);
    }

    if (obj.isList()) {
        const auto& src = *obj.asList();
        return Value(std::make_shared<std::vector<Value>>(src.begin() + start, src.begin() + end));
    }
    return Value(obj.asString().substr(static_cast<size_t>(start), static_cast<size_t>(end - start)));
}

Value Interpreter::evalMember(const MemberExpr* expr) {
    Value obj = evalExpr(expr->object.get());
    if (obj.isStructInstance()) {
        auto inst = obj.asStructInstance();
        auto fit = inst->fields.find(expr->member);
        if (fit != inst->fields.end()) {
            return fit->second;
        }
        auto mit = inst->type->methods.find(expr->member);
        if (mit != inst->type->methods.end()) {
            if (auto* uf = dynamic_cast<const UserFunction*>(mit->second.get())) {
                return Value(uf->bindThis(inst));
            }
            return Value(mit->second);
        }
        runtimeError(expr->span,
                     "Struct '" + inst->type->structName + "' has no member '" + expr->member + "'");
    }
    if (obj.isModule()) {
        const auto& ex = obj.asModule()->exports;
        auto it = ex.find(expr->member);
        if (it == ex.end()) {
            runtimeError(expr->span,
                         "Module '" + obj.asModule()->name + "' has no export '" + expr->member + "'");
        }
        return it->second;
    }
    runtimeError(expr->span, "Member access '.' requires a struct instance or module, got " + obj.typeName());
}

} // namespace dragon
