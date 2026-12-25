#include "ast.h"

#include <sstream>

namespace dragon {

namespace {

void indent(std::ostringstream& out, int depth) {
    for (int i = 0; i < depth; ++i) {
        out << "  ";
    }
}

void dumpExpr(std::ostringstream& out, const Expr* expr, int depth) {
    if (!expr) {
        indent(out, depth);
        out << "<null-expr>\n";
        return;
    }

    indent(out, depth);
    if (auto* lit = dynamic_cast<const LiteralExpr*>(expr)) {
        out << "Literal(";
        if (std::holds_alternative<std::monostate>(lit->value)) {
            out << "null";
        } else if (auto* iv = std::get_if<int64_t>(&lit->value)) {
            out << "int:" << *iv;
        } else if (auto* dv = std::get_if<double>(&lit->value)) {
            out << "float:" << *dv;
        } else if (auto* bv = std::get_if<bool>(&lit->value)) {
            out << "bool:" << (*bv ? "true" : "false");
        } else if (auto* sv = std::get_if<std::string>(&lit->value)) {
            out << "string:\"" << *sv << "\"";
        }
        out << ")\n";
    } else if (auto* id = dynamic_cast<const IdentifierExpr*>(expr)) {
        out << "Identifier(" << id->name << ")\n";
    } else if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        out << "Unary(" << un->op << ")\n";
        dumpExpr(out, un->operand.get(), depth + 1);
    } else if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        out << "Binary(" << bin->op << ")\n";
        dumpExpr(out, bin->left.get(), depth + 1);
        dumpExpr(out, bin->right.get(), depth + 1);
    } else if (auto* log = dynamic_cast<const LogicalExpr*>(expr)) {
        out << "Logical(" << log->op << ")\n";
        dumpExpr(out, log->left.get(), depth + 1);
        dumpExpr(out, log->right.get(), depth + 1);
    } else if (auto* grp = dynamic_cast<const GroupingExpr*>(expr)) {
        out << "Grouping\n";
        dumpExpr(out, grp->inner.get(), depth + 1);
    } else if (auto* assign = dynamic_cast<const AssignExpr*>(expr)) {
        out << "Assign\n";
        dumpExpr(out, assign->target.get(), depth + 1);
        dumpExpr(out, assign->value.get(), depth + 1);
    } else if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
        out << "Call\n";
        dumpExpr(out, call->callee.get(), depth + 1);
        for (const auto& arg : call->args) {
            dumpExpr(out, arg.get(), depth + 1);
        }
    } else if (auto* list = dynamic_cast<const ListExpr*>(expr)) {
        out << "List\n";
        for (const auto& elem : list->elements) {
            dumpExpr(out, elem.get(), depth + 1);
        }
    } else if (auto* idx = dynamic_cast<const IndexExpr*>(expr)) {
        out << "Index\n";
        dumpExpr(out, idx->object.get(), depth + 1);
        dumpExpr(out, idx->index.get(), depth + 1);
    } else {
        out << "<unknown-expr>\n";
    }
}

void dumpStmt(std::ostringstream& out, const Stmt* stmt, int depth) {
    if (!stmt) {
        indent(out, depth);
        out << "<null-stmt>\n";
        return;
    }

    indent(out, depth);
    if (auto* letStmt = dynamic_cast<const LetStmt*>(stmt)) {
        out << "LetStmt(" << letStmt->name << ")\n";
        dumpExpr(out, letStmt->initializer.get(), depth + 1);
    } else if (auto* sayStmt = dynamic_cast<const SayStmt*>(stmt)) {
        out << "SayStmt\n";
        dumpExpr(out, sayStmt->expr.get(), depth + 1);
    } else if (auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
        out << "ExprStmt\n";
        dumpExpr(out, exprStmt->expr.get(), depth + 1);
    } else if (auto* blockStmt = dynamic_cast<const BlockStmt*>(stmt)) {
        out << "BlockStmt\n";
        for (const auto& s : blockStmt->statements) {
            dumpStmt(out, s.get(), depth + 1);
        }
    } else if (auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
        out << "IfStmt\n";
        dumpExpr(out, ifStmt->condition.get(), depth + 1);
        dumpStmt(out, ifStmt->thenBranch.get(), depth + 1);
        if (ifStmt->elseBranch) {
            indent(out, depth);
            out << "Else\n";
            dumpStmt(out, ifStmt->elseBranch.get(), depth + 1);
        }
    } else if (auto* whileStmt = dynamic_cast<const WhileStmt*>(stmt)) {
        out << "WhileStmt\n";
        dumpExpr(out, whileStmt->condition.get(), depth + 1);
        dumpStmt(out, whileStmt->body.get(), depth + 1);
    } else if (auto* forStmt = dynamic_cast<const ForStmt*>(stmt)) {
        out << "ForStmt(" << forStmt->varName << ")\n";
        dumpExpr(out, forStmt->iterable.get(), depth + 1);
        dumpStmt(out, forStmt->body.get(), depth + 1);
    } else if (auto* defStmt = dynamic_cast<const DefStmt*>(stmt)) {
        out << "DefStmt(" << defStmt->name << "(";
        for (size_t i = 0; i < defStmt->params.size(); ++i) {
            if (i > 0) out << ", ";
            out << defStmt->params[i];
        }
        out << "))\n";
        dumpStmt(out, defStmt->body.get(), depth + 1);
    } else if (auto* retStmt = dynamic_cast<const ReturnStmt*>(stmt)) {
        out << "ReturnStmt\n";
        if (retStmt->value) {
            dumpExpr(out, retStmt->value.get(), depth + 1);
        }
    } else if (dynamic_cast<const BreakStmt*>(stmt)) {
        out << "BreakStmt\n";
    } else if (dynamic_cast<const ContinueStmt*>(stmt)) {
        out << "ContinueStmt\n";
    } else {
        out << "<unknown-stmt>\n";
    }
}

} // namespace

std::string dumpAst(const Program& program) {
    std::ostringstream out;
    out << "Program\n";
    for (const auto& stmt : program.statements) {
        dumpStmt(out, stmt.get(), 1);
    }
    return out.str();
}

} // namespace dragon
