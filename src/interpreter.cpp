#include "interpreter.h"

#include "builtins.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <unordered_set>

namespace dragon {

namespace {

struct ReturnSignal {
    Value value;
};

struct BreakSignal {};
struct ContinueSignal {};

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
                 std::vector<std::string> params,
                 std::shared_ptr<BlockStmt> body,
                 std::shared_ptr<Environment> closure)
        : name_(std::move(name)),
          params_(std::move(params)),
          body_(std::move(body)),
          closure_(std::move(closure)) {}

    std::string name() const override { return name_; }
    size_t minArity() const override { return params_.size(); }
    size_t maxArity() const override { return params_.size(); }
    const std::shared_ptr<Environment>& closure() const { return closure_; }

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
        for (size_t i = 0; i < params_.size(); ++i) {
            fnEnv->define(params_[i], args[i], false, callSpan);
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
    std::vector<std::string> params_;
    std::shared_ptr<BlockStmt> body_;
    std::shared_ptr<Environment> closure_;
};

Interpreter::Interpreter(RuntimeConfig config)
    : config_(config),
      globals_(std::make_shared<Environment>()),
      env_(globals_) {
    allEnvs_.push_back(globals_);
    registerStdlib(globals_);
}

Interpreter::~Interpreter() {
    // Break any self-referential closure cycles across all environments on teardown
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
    std::unordered_set<const std::vector<Value>*> visitedLists;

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
            const auto* listPtr = v.asList().get();
            if (visitedLists.insert(listPtr).second) {
                for (const auto& elem : *listPtr) {
                    self(self, elem);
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
    steps_++;
    if (config_.maxSteps > 0 && steps_ > config_.maxSteps) {
        runtimeError(span, "Execution step budget (" + std::to_string(config_.maxSteps) + ") exceeded");
    }
}

void Interpreter::execute(const Program& program, bool allowGlobalRedefine) {
    for (const auto& stmt : program.statements) {
        executeStmt(stmt.get(), allowGlobalRedefine);
        if (allEnvs_.size() >= nextCycleCollectSize_ && callStack_.empty()) {
            collectUnreachableCycles();
        }
    }
    if (allEnvs_.size() >= nextPruneSize_ && callStack_.empty()) {
        collectUnreachableCycles();
    }
}

Value Interpreter::evaluateExpression(const Expr* expr) {
    return evalExpr(expr);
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
            env_->define(letStmt->name, std::move(val), allowRedefine, letStmt->span);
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
        } else {
            runtimeError(forStmt->iterable->span,
                         "for-loop iterable must be a list or string, got " + iterVal.typeName());
        }
    } else if (auto* defStmt = dynamic_cast<const DefStmt*>(stmt)) {
        auto fn = std::make_shared<UserFunction>(defStmt->name, defStmt->params, defStmt->body, env_);
        try {
            env_->define(defStmt->name, Value(fn), allowRedefine, defStmt->span);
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
    } else if (auto* idx = dynamic_cast<const IndexExpr*>(expr)) {
        return evalIndex(idx);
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

Value Interpreter::evalBinary(const BinaryExpr* expr) {
    Value left = evalExpr(expr->left.get());
    Value right = evalExpr(expr->right.get());
    const std::string& op = expr->op;

    if (op == "==") return Value(left.equals(right));
    if (op == "!=") return Value(!left.equals(right));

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
            if (checkAddOverflow(a, b, out)) runtimeError(expr->span, "Integer addition overflow");
            return Value(out);
        }
        if (op == "-") {
            if (checkSubOverflow(a, b, out)) runtimeError(expr->span, "Integer subtraction overflow");
            return Value(out);
        }
        if (op == "*") {
            if (checkMulOverflow(a, b, out)) runtimeError(expr->span, "Integer multiplication overflow");
            return Value(out);
        }
        if (op == "/") {
            if (b == 0) runtimeError(expr->span, "Division by zero");
            if (a == std::numeric_limits<int64_t>::min() && b == -1) {
                runtimeError(expr->span, "Integer division overflow");
            }
            return Value(a / b);
        }
        if (op == "%") {
            if (b == 0) runtimeError(expr->span, "Modulo by zero");
            if (a == std::numeric_limits<int64_t>::min() && b == -1) {
                runtimeError(expr->span, "Integer modulo overflow");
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
            if (b == 0.0) runtimeError(expr->span, "Division by zero");
            return Value(a / b);
        }
        if (op == "%") {
            runtimeError(expr->span, "Modulo '%' requires integer operands");
        }
    }

    runtimeError(expr->span,
                 "Invalid operands for '" + op + "': " + left.typeName() + " and " + right.typeName());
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
    if (auto* id = dynamic_cast<const IdentifierExpr*>(expr->target.get())) {
        Value val = evalExpr(expr->value.get());
        try {
            env_->assign(id->name, val, expr->span);
        } catch (const DragonError& err) {
            runtimeError(err.span(), err.what());
        }
        return val;
    }

    if (auto* idxExpr = dynamic_cast<const IndexExpr*>(expr->target.get())) {
        Value obj = evalExpr(idxExpr->object.get());
        Value idx = evalExpr(idxExpr->index.get());
        Value val = evalExpr(expr->value.get());

        if (!obj.isList()) {
            runtimeError(idxExpr->span, "Index assignment requires a list, got " + obj.typeName());
        }
        if (!idx.isInt()) {
            runtimeError(idxExpr->index->span, "List index must be an integer, got " + idx.typeName());
        }
        int64_t i = idx.asInt();
        auto& vec = *obj.asList();
        if (i < 0 || static_cast<size_t>(i) >= vec.size()) {
            runtimeError(idxExpr->span,
                         "List index " + std::to_string(i) + " out of bounds for length " + std::to_string(vec.size()));
        }
        if (wouldCreateListCycle(obj.asList().get(), val)) {
            runtimeError(idxExpr->span, "Cyclic list reference is not allowed in index assignment");
        }
        vec[static_cast<size_t>(i)] = val;
        return val;
    }

    runtimeError(expr->span, "Invalid assignment target");
}

Value Interpreter::evalCall(const CallExpr* expr) {
    Value calleeVal = evalExpr(expr->callee.get());
    if (!calleeVal.isCallable()) {
        runtimeError(expr->span, "Value of type '" + calleeVal.typeName() + "' is not callable");
    }

    std::vector<Value> args;
    args.reserve(expr->args.size());
    for (const auto& argExpr : expr->args) {
        args.push_back(evalExpr(argExpr.get()));
    }

    const CallablePtr& fn = calleeVal.asCallable();
    if (args.size() < fn->minArity() || args.size() > fn->maxArity()) {
        std::string expected = (fn->minArity() == fn->maxArity())
                                   ? std::to_string(fn->minArity())
                                   : std::to_string(fn->minArity()) + ".." + std::to_string(fn->maxArity());
        runtimeError(expr->span,
                     "Function '" + fn->name() + "' expected " + expected +
                     " argument(s), got " + std::to_string(args.size()));
    }

    return fn->call(*this, args, expr->span);
}

Value Interpreter::evalIndex(const IndexExpr* expr) {
    Value obj = evalExpr(expr->object.get());
    Value idx = evalExpr(expr->index.get());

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

} // namespace dragon
