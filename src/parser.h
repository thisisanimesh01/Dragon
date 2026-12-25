#ifndef DRAGON_PARSER_H
#define DRAGON_PARSER_H

#include "ast.h"
#include "diagnostic.h"
#include "lexer.h"
#include <vector>

namespace dragon {

class ParseErrorCollection : public std::runtime_error {
public:
    explicit ParseErrorCollection(std::vector<DragonError> errs)
        : std::runtime_error(errs.empty() ? "Syntax error" : errs.front().what()),
          errors_(std::move(errs)) {}

    const std::vector<DragonError>& errors() const noexcept { return errors_; }

private:
    std::vector<DragonError> errors_;
};

class Parser {
public:
    explicit Parser(std::vector<Token> tokens, size_t maxDepth = 256);
    Program parse();

private:
    std::vector<Token> tokens_;
    size_t current_ = 0;
    size_t depth_ = 0;
    size_t maxDepth_;
    std::vector<DragonError> errors_;

    class DepthGuard {
    public:
        explicit DepthGuard(Parser& p, const SourceSpan& span);
        ~DepthGuard();
        DepthGuard(const DepthGuard&) = delete;
        DepthGuard& operator=(const DepthGuard&) = delete;
    private:
        Parser& parser_;
    };

    bool isAtEnd() const;
    const Token& peek() const;
    const Token& previous() const;
    const Token& advance();
    bool check(TokenType type) const;
    bool match(TokenType type);
    bool matchAny(std::initializer_list<TokenType> types);
    const Token& consume(TokenType type, const std::string& message);

    void skipTerminators();
    void skipNewlines();
    void expectTerminator(const std::string& message);
    void synchronize();
    void recordError(const SourceSpan& span, const std::string& message);

    StmtPtr parseStatement();
    StmtPtr parseLetStmt(bool isConst = false);
    StmtPtr parseSayStmt();
    StmtPtr parseIfStmt();
    StmtPtr parseWhileStmt();
    StmtPtr parseForStmt();
    StmtPtr parseDefStmt();
    StmtPtr parseStructStmt();
    StmtPtr parseReturnStmt();
    StmtPtr parseBreakStmt();
    StmtPtr parseContinueStmt();
    StmtPtr parseTryStmt();
    StmtPtr parseThrowStmt();
    StmtPtr parseImportStmt();
    StmtPtr parseExportStmt();
    std::unique_ptr<BlockStmt> parseBlockStmt();
    StmtPtr parseExprStmt();

    std::vector<ParamSpec> parseParamList();

    ExprPtr parseExpression();
    ExprPtr parseAssignment();
    ExprPtr parseLogicalOr();
    ExprPtr parseLogicalAnd();
    ExprPtr parseEquality();
    ExprPtr parseComparison();
    ExprPtr parseTerm();
    ExprPtr parseFactor();
    ExprPtr parseUnary();
    ExprPtr parsePostfix();
    ExprPtr parsePrimary();
    ExprPtr parseMapLiteral();
    ExprPtr parseFnExpr();
    ExprPtr parseInterpString();
};

Program parse(const std::vector<Token>& tokens, size_t maxDepth = 256);

} // namespace dragon

#endif // DRAGON_PARSER_H
