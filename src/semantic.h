#ifndef DRAGON_SEMANTIC_H
#define DRAGON_SEMANTIC_H

#include "ast.h"
#include "diagnostic.h"
#include <vector>

namespace dragon {

class SemanticErrorCollection : public std::runtime_error {
public:
    explicit SemanticErrorCollection(std::vector<DragonError> errs)
        : std::runtime_error(errs.empty() ? "Semantic error" : errs.front().what()),
          errors_(std::move(errs)) {}

    const std::vector<DragonError>& errors() const noexcept { return errors_; }

private:
    std::vector<DragonError> errors_;
};

class SemanticAnalyzer {
public:
    void analyze(const Program& program);

private:
    int functionDepth_ = 0;
    int loopDepth_ = 0;
    std::vector<DragonError> errors_;

    void analyzeStmt(const Stmt* stmt);
    void analyzeBlock(const BlockStmt* block);
    void analyzeExpr(const Expr* expr);
    void recordError(const SourceSpan& span, const std::string& message);
};

} // namespace dragon

#endif // DRAGON_SEMANTIC_H
