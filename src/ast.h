#ifndef DRAGON_AST_H
#define DRAGON_AST_H

#include "diagnostic.h"
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace dragon {

struct Expr;
struct Stmt;

using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

// -------------------- Expressions --------------------

struct Expr {
    SourceSpan span;
    explicit Expr(SourceSpan s) : span(std::move(s)) {}
    virtual ~Expr() = default;
};

using LiteralValue = std::variant<std::monostate, int64_t, double, bool, std::string>;

struct LiteralExpr : Expr {
    LiteralValue value;
    LiteralExpr(SourceSpan s, LiteralValue v)
        : Expr(std::move(s)), value(std::move(v)) {}
};

struct IdentifierExpr : Expr {
    std::string name;
    IdentifierExpr(SourceSpan s, std::string n)
        : Expr(std::move(s)), name(std::move(n)) {}
};

struct UnaryExpr : Expr {
    std::string op;
    ExprPtr operand;
    UnaryExpr(SourceSpan s, std::string o, ExprPtr rhs)
        : Expr(std::move(s)), op(std::move(o)), operand(std::move(rhs)) {}
};

struct BinaryExpr : Expr {
    ExprPtr left;
    std::string op;
    ExprPtr right;
    BinaryExpr(SourceSpan s, ExprPtr l, std::string o, ExprPtr r)
        : Expr(std::move(s)), left(std::move(l)), op(std::move(o)), right(std::move(r)) {}
};

struct LogicalExpr : Expr {
    ExprPtr left;
    std::string op;
    ExprPtr right;
    LogicalExpr(SourceSpan s, ExprPtr l, std::string o, ExprPtr r)
        : Expr(std::move(s)), left(std::move(l)), op(std::move(o)), right(std::move(r)) {}
};

struct GroupingExpr : Expr {
    ExprPtr inner;
    GroupingExpr(SourceSpan s, ExprPtr e)
        : Expr(std::move(s)), inner(std::move(e)) {}
};

struct AssignExpr : Expr {
    ExprPtr target;
    ExprPtr value;
    AssignExpr(SourceSpan s, ExprPtr t, ExprPtr v)
        : Expr(std::move(s)), target(std::move(t)), value(std::move(v)) {}
};

struct CallExpr : Expr {
    ExprPtr callee;
    std::vector<ExprPtr> args;
    CallExpr(SourceSpan s, ExprPtr c, std::vector<ExprPtr> a)
        : Expr(std::move(s)), callee(std::move(c)), args(std::move(a)) {}
};

struct ListExpr : Expr {
    std::vector<ExprPtr> elements;
    ListExpr(SourceSpan s, std::vector<ExprPtr> elems)
        : Expr(std::move(s)), elements(std::move(elems)) {}
};

struct IndexExpr : Expr {
    ExprPtr object;
    ExprPtr index;
    IndexExpr(SourceSpan s, ExprPtr obj, ExprPtr idx)
        : Expr(std::move(s)), object(std::move(obj)), index(std::move(idx)) {}
};

// -------------------- Statements --------------------

struct Stmt {
    SourceSpan span;
    explicit Stmt(SourceSpan s) : span(std::move(s)) {}
    virtual ~Stmt() = default;
};

struct LetStmt : Stmt {
    std::string name;
    ExprPtr initializer;
    LetStmt(SourceSpan s, std::string n, ExprPtr init)
        : Stmt(std::move(s)), name(std::move(n)), initializer(std::move(init)) {}
};

struct SayStmt : Stmt {
    ExprPtr expr;
    SayStmt(SourceSpan s, ExprPtr e)
        : Stmt(std::move(s)), expr(std::move(e)) {}
};

struct ExprStmt : Stmt {
    ExprPtr expr;
    ExprStmt(SourceSpan s, ExprPtr e)
        : Stmt(std::move(s)), expr(std::move(e)) {}
};

struct BlockStmt : Stmt {
    std::vector<StmtPtr> statements;
    BlockStmt(SourceSpan s, std::vector<StmtPtr> stmts)
        : Stmt(std::move(s)), statements(std::move(stmts)) {}
};

struct IfStmt : Stmt {
    ExprPtr condition;
    std::unique_ptr<BlockStmt> thenBranch;
    StmtPtr elseBranch; // nullptr, IfStmt (else if), or BlockStmt (else)
    IfStmt(SourceSpan s, ExprPtr cond, std::unique_ptr<BlockStmt> thenB, StmtPtr elseB)
        : Stmt(std::move(s)),
          condition(std::move(cond)),
          thenBranch(std::move(thenB)),
          elseBranch(std::move(elseB)) {}
};

struct WhileStmt : Stmt {
    ExprPtr condition;
    std::unique_ptr<BlockStmt> body;
    WhileStmt(SourceSpan s, ExprPtr cond, std::unique_ptr<BlockStmt> b)
        : Stmt(std::move(s)), condition(std::move(cond)), body(std::move(b)) {}
};

struct ForStmt : Stmt {
    std::string varName;
    ExprPtr iterable;
    std::unique_ptr<BlockStmt> body;
    ForStmt(SourceSpan s, std::string var, ExprPtr iter, std::unique_ptr<BlockStmt> b)
        : Stmt(std::move(s)),
          varName(std::move(var)),
          iterable(std::move(iter)),
          body(std::move(b)) {}
};

struct DefStmt : Stmt {
    std::string name;
    std::vector<std::string> params;
    std::shared_ptr<BlockStmt> body;
    DefStmt(SourceSpan s, std::string n, std::vector<std::string> p, std::shared_ptr<BlockStmt> b)
        : Stmt(std::move(s)),
          name(std::move(n)),
          params(std::move(p)),
          body(std::move(b)) {}
};

struct ReturnStmt : Stmt {
    ExprPtr value; // may be nullptr
    ReturnStmt(SourceSpan s, ExprPtr v)
        : Stmt(std::move(s)), value(std::move(v)) {}
};

struct BreakStmt : Stmt {
    explicit BreakStmt(SourceSpan s) : Stmt(std::move(s)) {}
};

struct ContinueStmt : Stmt {
    explicit ContinueStmt(SourceSpan s) : Stmt(std::move(s)) {}
};

struct Program {
    std::vector<StmtPtr> statements;
};

std::string dumpAst(const Program& program);

} // namespace dragon

#endif // DRAGON_AST_H
