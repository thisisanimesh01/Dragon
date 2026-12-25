#include "semantic.h"

#include <unordered_set>

namespace dragon {

void SemanticAnalyzer::recordError(const SourceSpan& span, const std::string& message) {
    errors_.emplace_back(ErrorCategory::Semantic, span, message);
}

void SemanticAnalyzer::analyze(const Program& program) {
    errors_.clear();
    functionDepth_ = 0;
    loopDepth_ = 0;

    for (const auto& stmt : program.statements) {
        analyzeStmt(stmt.get());
    }

    if (!errors_.empty()) {
        throw SemanticErrorCollection(std::move(errors_));
    }
}

void SemanticAnalyzer::analyzeBlock(const BlockStmt* block) {
    if (!block) return;
    for (const auto& stmt : block->statements) {
        analyzeStmt(stmt.get());
    }
}

void SemanticAnalyzer::analyzeStmt(const Stmt* stmt) {
    if (!stmt) return;

    if (auto* letStmt = dynamic_cast<const LetStmt*>(stmt)) {
        analyzeExpr(letStmt->initializer.get());
    } else if (auto* sayStmt = dynamic_cast<const SayStmt*>(stmt)) {
        analyzeExpr(sayStmt->expr.get());
    } else if (auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
        analyzeExpr(exprStmt->expr.get());
    } else if (auto* blockStmt = dynamic_cast<const BlockStmt*>(stmt)) {
        analyzeBlock(blockStmt);
    } else if (auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
        analyzeExpr(ifStmt->condition.get());
        analyzeBlock(ifStmt->thenBranch.get());
        if (ifStmt->elseBranch) {
            analyzeStmt(ifStmt->elseBranch.get());
        }
    } else if (auto* whileStmt = dynamic_cast<const WhileStmt*>(stmt)) {
        analyzeExpr(whileStmt->condition.get());
        loopDepth_++;
        analyzeBlock(whileStmt->body.get());
        loopDepth_--;
    } else if (auto* forStmt = dynamic_cast<const ForStmt*>(stmt)) {
        analyzeExpr(forStmt->iterable.get());
        loopDepth_++;
        analyzeBlock(forStmt->body.get());
        loopDepth_--;
    } else if (auto* defStmt = dynamic_cast<const DefStmt*>(stmt)) {
        std::unordered_set<std::string> seenParams;
        for (const auto& param : defStmt->params) {
            if (!seenParams.insert(param.name).second) {
                recordError(defStmt->span, "Duplicate parameter name '" + param.name + "' in function '" + defStmt->name + "'");
            }
            if (param.defaultValue) {
                analyzeExpr(param.defaultValue.get());
            }
        }
        int savedLoopDepth = loopDepth_;
        loopDepth_ = 0;
        functionDepth_++;
        analyzeBlock(defStmt->body.get());
        functionDepth_--;
        loopDepth_ = savedLoopDepth;
    } else if (auto* structStmt = dynamic_cast<const StructStmt*>(stmt)) {
        std::unordered_set<std::string> seenFields;
        for (const auto& f : structStmt->fields) {
            if (!seenFields.insert(f).second) {
                recordError(structStmt->span, "Duplicate field '" + f + "' in struct '" + structStmt->name + "'");
            }
        }
        for (const auto& m : structStmt->methods) {
            analyzeStmt(m.get());
        }
    } else if (auto* retStmt = dynamic_cast<const ReturnStmt*>(stmt)) {
        if (functionDepth_ == 0) {
            recordError(retStmt->span, "'return' statement outside of function");
        }
        if (retStmt->value) {
            analyzeExpr(retStmt->value.get());
        }
    } else if (auto* brkStmt = dynamic_cast<const BreakStmt*>(stmt)) {
        if (loopDepth_ == 0) {
            recordError(brkStmt->span, "'break' statement outside of loop");
        }
    } else if (auto* contStmt = dynamic_cast<const ContinueStmt*>(stmt)) {
        if (loopDepth_ == 0) {
            recordError(contStmt->span, "'continue' statement outside of loop");
        }
    } else if (auto* tryStmt = dynamic_cast<const TryStmt*>(stmt)) {
        analyzeBlock(tryStmt->tryBlock.get());
        if (tryStmt->catchBlock) analyzeBlock(tryStmt->catchBlock.get());
        if (tryStmt->finallyBlock) analyzeBlock(tryStmt->finallyBlock.get());
    } else if (auto* throwStmt = dynamic_cast<const ThrowStmt*>(stmt)) {
        analyzeExpr(throwStmt->value.get());
    } else if (auto* expStmt = dynamic_cast<const ExportStmt*>(stmt)) {
        if (expStmt->decl) analyzeStmt(expStmt->decl.get());
    }
}

void SemanticAnalyzer::analyzeExpr(const Expr* expr) {
    if (!expr) return;

    if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        analyzeExpr(un->operand.get());
    } else if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        analyzeExpr(bin->left.get());
        analyzeExpr(bin->right.get());
    } else if (auto* log = dynamic_cast<const LogicalExpr*>(expr)) {
        analyzeExpr(log->left.get());
        analyzeExpr(log->right.get());
    } else if (auto* grp = dynamic_cast<const GroupingExpr*>(expr)) {
        analyzeExpr(grp->inner.get());
    } else if (auto* assign = dynamic_cast<const AssignExpr*>(expr)) {
        bool validTarget = dynamic_cast<const IdentifierExpr*>(assign->target.get()) != nullptr ||
                           dynamic_cast<const IndexExpr*>(assign->target.get()) != nullptr ||
                           dynamic_cast<const MemberExpr*>(assign->target.get()) != nullptr;
        if (!validTarget) {
            recordError(assign->span, "Invalid assignment target");
        }
        analyzeExpr(assign->target.get());
        analyzeExpr(assign->value.get());
    } else if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
        analyzeExpr(call->callee.get());
        for (const auto& arg : call->args) {
            analyzeExpr(arg.get());
        }
    } else if (auto* list = dynamic_cast<const ListExpr*>(expr)) {
        for (const auto& elem : list->elements) {
            analyzeExpr(elem.get());
        }
    } else if (auto* map = dynamic_cast<const MapExpr*>(expr)) {
        for (const auto& kv : map->entries) {
            analyzeExpr(kv.first.get());
            analyzeExpr(kv.second.get());
        }
    } else if (auto* idx = dynamic_cast<const IndexExpr*>(expr)) {
        analyzeExpr(idx->object.get());
        analyzeExpr(idx->index.get());
    } else if (auto* sl = dynamic_cast<const SliceExpr*>(expr)) {
        analyzeExpr(sl->object.get());
        if (sl->start) analyzeExpr(sl->start.get());
        if (sl->end) analyzeExpr(sl->end.get());
    } else if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        analyzeExpr(mem->object.get());
    } else if (auto* fn = dynamic_cast<const FnExpr*>(expr)) {
        std::unordered_set<std::string> seenParams;
        for (const auto& param : fn->params) {
            if (!seenParams.insert(param.name).second) {
                recordError(fn->span, "Duplicate parameter name '" + param.name + "' in anonymous function");
            }
            if (param.defaultValue) analyzeExpr(param.defaultValue.get());
        }
        int savedLoopDepth = loopDepth_;
        loopDepth_ = 0;
        functionDepth_++;
        analyzeBlock(fn->body.get());
        functionDepth_--;
        loopDepth_ = savedLoopDepth;
    } else if (auto* interp = dynamic_cast<const InterpStringExpr*>(expr)) {
        for (const auto& ex : interp->exprs) {
            analyzeExpr(ex.get());
        }
    }
}

} // namespace dragon
