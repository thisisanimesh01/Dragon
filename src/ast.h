#ifndef DRAGON_AST_H
#define DRAGON_AST_H

#include "diagnostic.h"
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace dragon {

struct Expr;
struct Stmt;
struct BlockStmt;
struct DefStmt;

using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

struct ParamSpec {
    std::string name;
    std::shared_ptr<Expr> defaultValue; // optional
    bool isVariadic = false;
};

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

struct ThisExpr : Expr {
    explicit ThisExpr(SourceSpan s) : Expr(std::move(s)) {}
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
    std::string op; // "=", "+=", "-=", "*=", "/=", "%="
    ExprPtr value;
    AssignExpr(SourceSpan s, ExprPtr t, std::string o, ExprPtr v)
        : Expr(std::move(s)), target(std::move(t)), op(std::move(o)), value(std::move(v)) {}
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

struct MapExpr : Expr {
    std::vector<std::pair<ExprPtr, ExprPtr>> entries;
    MapExpr(SourceSpan s, std::vector<std::pair<ExprPtr, ExprPtr>> e)
        : Expr(std::move(s)), entries(std::move(e)) {}
};

struct IndexExpr : Expr {
    ExprPtr object;
    ExprPtr index;
    IndexExpr(SourceSpan s, ExprPtr obj, ExprPtr idx)
        : Expr(std::move(s)), object(std::move(obj)), index(std::move(idx)) {}
};

struct SliceExpr : Expr {
    ExprPtr object;
    ExprPtr start; // may be nullptr
    ExprPtr end;   // may be nullptr
    SliceExpr(SourceSpan s, ExprPtr obj, ExprPtr st, ExprPtr en)
        : Expr(std::move(s)), object(std::move(obj)), start(std::move(st)), end(std::move(en)) {}
};

struct MemberExpr : Expr {
    ExprPtr object;
    std::string member;
    MemberExpr(SourceSpan s, ExprPtr obj, std::string m)
        : Expr(std::move(s)), object(std::move(obj)), member(std::move(m)) {}
};

struct FnExpr : Expr {
    std::vector<ParamSpec> params;
    std::shared_ptr<BlockStmt> body;
    FnExpr(SourceSpan s, std::vector<ParamSpec> p, std::shared_ptr<BlockStmt> b)
        : Expr(std::move(s)), params(std::move(p)), body(std::move(b)) {}
};

struct InterpStringExpr : Expr {
    std::vector<std::string> literals; // size = exprs.size() + 1
    std::vector<ExprPtr> exprs;
    InterpStringExpr(SourceSpan s, std::vector<std::string> lits, std::vector<ExprPtr> ex)
        : Expr(std::move(s)), literals(std::move(lits)), exprs(std::move(ex)) {}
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
    bool isConst = false;
    LetStmt(SourceSpan s, std::string n, ExprPtr init, bool c = false)
        : Stmt(std::move(s)), name(std::move(n)), initializer(std::move(init)), isConst(c) {}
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
    StmtPtr elseBranch;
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
    std::vector<ParamSpec> params;
    std::shared_ptr<BlockStmt> body;
    DefStmt(SourceSpan s, std::string n, std::vector<ParamSpec> p, std::shared_ptr<BlockStmt> b)
        : Stmt(std::move(s)),
          name(std::move(n)),
          params(std::move(p)),
          body(std::move(b)) {}
};

struct StructStmt : Stmt {
    std::string name;
    std::vector<std::string> fields;
    std::vector<std::shared_ptr<DefStmt>> methods;
    StructStmt(SourceSpan s,
               std::string n,
               std::vector<std::string> f,
               std::vector<std::shared_ptr<DefStmt>> m)
        : Stmt(std::move(s)),
          name(std::move(n)),
          fields(std::move(f)),
          methods(std::move(m)) {}
};

struct ReturnStmt : Stmt {
    ExprPtr value;
    ReturnStmt(SourceSpan s, ExprPtr v)
        : Stmt(std::move(s)), value(std::move(v)) {}
};

struct BreakStmt : Stmt {
    explicit BreakStmt(SourceSpan s) : Stmt(std::move(s)) {}
};

struct ContinueStmt : Stmt {
    explicit ContinueStmt(SourceSpan s) : Stmt(std::move(s)) {}
};

struct TryStmt : Stmt {
    std::unique_ptr<BlockStmt> tryBlock;
    std::string catchVar;
    std::unique_ptr<BlockStmt> catchBlock;
    std::unique_ptr<BlockStmt> finallyBlock;
    TryStmt(SourceSpan s,
            std::unique_ptr<BlockStmt> tb,
            std::string cv,
            std::unique_ptr<BlockStmt> cb,
            std::unique_ptr<BlockStmt> fb)
        : Stmt(std::move(s)),
          tryBlock(std::move(tb)),
          catchVar(std::move(cv)),
          catchBlock(std::move(cb)),
          finallyBlock(std::move(fb)) {}
};

struct ThrowStmt : Stmt {
    ExprPtr value;
    ThrowStmt(SourceSpan s, ExprPtr v)
        : Stmt(std::move(s)), value(std::move(v)) {}
};

struct ImportStmt : Stmt {
    std::string path;
    std::string alias;
    ImportStmt(SourceSpan s, std::string p, std::string a)
        : Stmt(std::move(s)), path(std::move(p)), alias(std::move(a)) {}
};

struct ExportStmt : Stmt {
    StmtPtr decl; // LetStmt, DefStmt, StructStmt, or nullptr if symbolName-only
    std::string symbolName;
    ExportStmt(SourceSpan s, StmtPtr d, std::string sym)
        : Stmt(std::move(s)), decl(std::move(d)), symbolName(std::move(sym)) {}
};

struct Program {
    std::vector<StmtPtr> statements;
};

std::string dumpAst(const Program& program);

} // namespace dragon

#endif // DRAGON_AST_H
