#include "parser.h"

#include <stdexcept>

namespace dragon {

namespace {

class SyncException : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

bool isTerminator(TokenType type) {
    return type == TokenType::NEWLINE || type == TokenType::SEMICOLON;
}

bool isStatementStart(TokenType type) {
    switch (type) {
        case TokenType::KW_LET:
        case TokenType::KW_CONST:
        case TokenType::KW_SAY:
        case TokenType::KW_IF:
        case TokenType::KW_WHILE:
        case TokenType::KW_FOR:
        case TokenType::KW_DEF:
        case TokenType::KW_STRUCT:
        case TokenType::KW_RETURN:
        case TokenType::KW_BREAK:
        case TokenType::KW_CONTINUE:
        case TokenType::KW_TRY:
        case TokenType::KW_THROW:
        case TokenType::KW_IMPORT:
        case TokenType::KW_EXPORT:
        case TokenType::LBRACE:
            return true;
        default:
            return false;
    }
}

} // namespace

Parser::DepthGuard::DepthGuard(Parser& p, const SourceSpan& span) : parser_(p) {
    if (parser_.depth_ >= parser_.maxDepth_) {
        throw DragonError(ErrorCategory::Syntax, span,
                          "Maximum parser nesting depth (" + std::to_string(parser_.maxDepth_) + ") exceeded");
    }
    parser_.depth_++;
}

Parser::DepthGuard::~DepthGuard() {
    if (parser_.depth_ > 0) {
        parser_.depth_--;
    }
}

Parser::Parser(std::vector<Token> tokens, size_t maxDepth)
    : tokens_(std::move(tokens)), maxDepth_(maxDepth) {}

bool Parser::isAtEnd() const {
    return current_ >= tokens_.size() || tokens_[current_].type == TokenType::END_OF_FILE;
}

const Token& Parser::peek() const {
    if (current_ >= tokens_.size()) {
        return tokens_.back();
    }
    return tokens_[current_];
}

const Token& Parser::previous() const {
    return tokens_[current_ - 1];
}

const Token& Parser::advance() {
    if (!isAtEnd()) {
        current_++;
    }
    return previous();
}

bool Parser::check(TokenType type) const {
    if (isAtEnd()) {
        return false;
    }
    return peek().type == type;
}

bool Parser::match(TokenType type) {
    if (check(type)) {
        advance();
        return true;
    }
    return false;
}

bool Parser::matchAny(std::initializer_list<TokenType> types) {
    for (TokenType t : types) {
        if (check(t)) {
            advance();
            return true;
        }
    }
    return false;
}

const Token& Parser::consume(TokenType type, const std::string& message) {
    if (check(type)) {
        return advance();
    }
    recordError(peek().span, message);
    throw SyncException(message);
}

void Parser::skipTerminators() {
    while (!isAtEnd() && isTerminator(peek().type)) {
        advance();
    }
}

void Parser::skipNewlines() {
    while (!isAtEnd() && check(TokenType::NEWLINE)) {
        advance();
    }
}

void Parser::expectTerminator(const std::string& message) {
    if (isAtEnd() || check(TokenType::RBRACE)) {
        return;
    }
    if (isTerminator(peek().type)) {
        skipTerminators();
        return;
    }
    recordError(peek().span, message);
    throw SyncException(message);
}

void Parser::recordError(const SourceSpan& span, const std::string& message) {
    errors_.emplace_back(ErrorCategory::Syntax, span, message);
}

void Parser::synchronize() {
    if (!isAtEnd()) {
        advance();
    }
    while (!isAtEnd()) {
        if (isTerminator(previous().type)) {
            skipTerminators();
            return;
        }
        if (check(TokenType::RBRACE) || isStatementStart(peek().type)) {
            return;
        }
        advance();
    }
}

Program Parser::parse() {
    Program program;
    skipTerminators();

    while (!isAtEnd()) {
        size_t before = current_;
        try {
            if (auto stmt = parseStatement()) {
                program.statements.push_back(std::move(stmt));
            }
        } catch (const SyncException&) {
            synchronize();
        } catch (const DragonError& err) {
            errors_.push_back(err);
            synchronize();
        }

        skipTerminators();
        if (current_ == before && !isAtEnd()) {
            recordError(peek().span, "Unexpected token '" + peek().lexeme + "'");
            advance();
        }
    }

    if (!errors_.empty()) {
        throw ParseErrorCollection(std::move(errors_));
    }
    return program;
}

StmtPtr Parser::parseStatement() {
    DepthGuard guard(*this, peek().span);

    if (match(TokenType::KW_LET)) return parseLetStmt(false);
    if (match(TokenType::KW_CONST)) return parseLetStmt(true);
    if (match(TokenType::KW_SAY)) return parseSayStmt();
    if (match(TokenType::KW_IF)) return parseIfStmt();
    if (match(TokenType::KW_WHILE)) return parseWhileStmt();
    if (match(TokenType::KW_FOR)) return parseForStmt();
    if (match(TokenType::KW_DEF)) return parseDefStmt();
    if (match(TokenType::KW_STRUCT)) return parseStructStmt();
    if (match(TokenType::KW_RETURN)) return parseReturnStmt();
    if (match(TokenType::KW_BREAK)) return parseBreakStmt();
    if (match(TokenType::KW_CONTINUE)) return parseContinueStmt();
    if (match(TokenType::KW_TRY)) return parseTryStmt();
    if (match(TokenType::KW_THROW)) return parseThrowStmt();
    if (match(TokenType::KW_IMPORT)) return parseImportStmt();
    if (match(TokenType::KW_EXPORT)) return parseExportStmt();
    if (check(TokenType::LBRACE)) return parseBlockStmt();

    return parseExprStmt();
}

StmtPtr Parser::parseLetStmt(bool isConst) {
    SourceSpan span = previous().span;
    std::string kw = isConst ? "const" : "let";
    const Token& nameTok = consume(TokenType::IDENTIFIER, "Expected variable name after '" + kw + "'");
    consume(TokenType::EQUAL, "Expected '=' after variable name");
    skipNewlines();
    ExprPtr init = parseExpression();
    expectTerminator("Expected newline or ';' after '" + kw + "' statement");
    return std::make_unique<LetStmt>(span, nameTok.lexeme, std::move(init), isConst);
}

StmtPtr Parser::parseSayStmt() {
    SourceSpan span = previous().span;
    ExprPtr expr = parseExpression();
    expectTerminator("Expected newline or ';' after 'say' statement");
    return std::make_unique<SayStmt>(span, std::move(expr));
}

StmtPtr Parser::parseIfStmt() {
    DepthGuard guard(*this, peek().span);
    SourceSpan span = previous().span;
    ExprPtr cond = parseExpression();
    skipNewlines();
    auto thenBranch = parseBlockStmt();

    StmtPtr elseBranch = nullptr;
    if (match(TokenType::KW_ELSE)) {
        skipNewlines();
        if (match(TokenType::KW_IF)) {
            elseBranch = parseIfStmt();
        } else {
            elseBranch = parseBlockStmt();
        }
    }

    return std::make_unique<IfStmt>(span, std::move(cond), std::move(thenBranch), std::move(elseBranch));
}

StmtPtr Parser::parseWhileStmt() {
    SourceSpan span = previous().span;
    ExprPtr cond = parseExpression();
    skipNewlines();
    auto body = parseBlockStmt();
    return std::make_unique<WhileStmt>(span, std::move(cond), std::move(body));
}

StmtPtr Parser::parseForStmt() {
    SourceSpan span = previous().span;
    const Token& varTok = consume(TokenType::IDENTIFIER, "Expected loop variable name after 'for'");
    consume(TokenType::KW_IN, "Expected 'in' after loop variable");
    ExprPtr iterable = parseExpression();
    skipNewlines();
    auto body = parseBlockStmt();
    return std::make_unique<ForStmt>(span, varTok.lexeme, std::move(iterable), std::move(body));
}

std::vector<ParamSpec> Parser::parseParamList() {
    std::vector<ParamSpec> params;
    bool seenDefault = false;
    bool seenVariadic = false;

    if (!check(TokenType::RPAREN)) {
        do {
            if (seenVariadic) {
                recordError(peek().span, "Variadic parameter must be the last parameter");
                throw SyncException("Variadic parameter must be last");
            }
            bool isVar = match(TokenType::ELLIPSIS);
            const Token& paramTok = consume(TokenType::IDENTIFIER, "Expected parameter name");
            ParamSpec spec;
            spec.name = paramTok.lexeme;
            spec.isVariadic = isVar;
            if (isVar) {
                if (check(TokenType::EQUAL)) {
                    recordError(peek().span, "Variadic parameter cannot have a default value");
                    throw SyncException("Variadic default");
                }
                seenVariadic = true;
            } else if (match(TokenType::EQUAL)) {
                seenDefault = true;
                spec.defaultValue = std::shared_ptr<Expr>(parseExpression());
            } else if (seenDefault) {
                recordError(paramTok.span, "Non-default parameter cannot follow default parameter");
                throw SyncException("Default parameter ordering");
            }
            params.push_back(std::move(spec));
        } while (match(TokenType::COMMA));
    }
    return params;
}

StmtPtr Parser::parseDefStmt() {
    SourceSpan span = previous().span;
    const Token& nameTok = consume(TokenType::IDENTIFIER, "Expected function name after 'def'");
    consume(TokenType::LPAREN, "Expected '(' after function name");
    std::vector<ParamSpec> params = parseParamList();
    consume(TokenType::RPAREN, "Expected ')' after parameter list");
    skipNewlines();

    auto uniqueBody = parseBlockStmt();
    std::shared_ptr<BlockStmt> sharedBody(std::move(uniqueBody));
    return std::make_unique<DefStmt>(span, nameTok.lexeme, std::move(params), std::move(sharedBody));
}

StmtPtr Parser::parseStructStmt() {
    SourceSpan span = previous().span;
    const Token& nameTok = consume(TokenType::IDENTIFIER, "Expected struct name after 'struct'");
    skipNewlines();
    consume(TokenType::LBRACE, "Expected '{' after struct name");
    skipTerminators();

    std::vector<std::string> fields;
    std::vector<std::shared_ptr<DefStmt>> methods;

    while (!isAtEnd() && !check(TokenType::RBRACE)) {
        if (match(TokenType::KW_DEF)) {
            auto defStmt = parseDefStmt();
            methods.push_back(std::shared_ptr<DefStmt>(static_cast<DefStmt*>(defStmt.release())));
        } else if (match(TokenType::IDENTIFIER)) {
            fields.push_back(previous().lexeme);
            while (match(TokenType::COMMA)) {
                const Token& nextField = consume(TokenType::IDENTIFIER, "Expected field name after ','");
                fields.push_back(nextField.lexeme);
            }
            expectTerminator("Expected newline, ',', or ';' after struct field");
        } else {
            recordError(peek().span, "Expected field name or 'def' method in struct body");
            throw SyncException("Invalid struct member");
        }
        skipTerminators();
    }

    consume(TokenType::RBRACE, "Expected '}' after struct body");
    return std::make_unique<StructStmt>(span, nameTok.lexeme, std::move(fields), std::move(methods));
}

StmtPtr Parser::parseReturnStmt() {
    SourceSpan span = previous().span;
    ExprPtr value = nullptr;
    if (!isAtEnd() && !isTerminator(peek().type) && !check(TokenType::RBRACE)) {
        value = parseExpression();
    }
    expectTerminator("Expected newline or ';' after 'return' statement");
    return std::make_unique<ReturnStmt>(span, std::move(value));
}

StmtPtr Parser::parseBreakStmt() {
    SourceSpan span = previous().span;
    expectTerminator("Expected newline or ';' after 'break'");
    return std::make_unique<BreakStmt>(span);
}

StmtPtr Parser::parseContinueStmt() {
    SourceSpan span = previous().span;
    expectTerminator("Expected newline or ';' after 'continue'");
    return std::make_unique<ContinueStmt>(span);
}

StmtPtr Parser::parseTryStmt() {
    SourceSpan span = previous().span;
    skipNewlines();
    auto tryBlock = parseBlockStmt();

    std::string catchVar;
    std::unique_ptr<BlockStmt> catchBlock = nullptr;
    std::unique_ptr<BlockStmt> finallyBlock = nullptr;

    skipNewlines();
    if (match(TokenType::KW_CATCH)) {
        if (match(TokenType::IDENTIFIER)) {
            catchVar = previous().lexeme;
        }
        skipNewlines();
        catchBlock = parseBlockStmt();
        skipNewlines();
    }

    if (match(TokenType::KW_FINALLY)) {
        skipNewlines();
        finallyBlock = parseBlockStmt();
    }

    if (!catchBlock && !finallyBlock) {
        recordError(span, "'try' statement requires at least a 'catch' or 'finally' block");
        throw SyncException("Incomplete try statement");
    }

    return std::make_unique<TryStmt>(span, std::move(tryBlock), std::move(catchVar),
                                     std::move(catchBlock), std::move(finallyBlock));
}

StmtPtr Parser::parseThrowStmt() {
    SourceSpan span = previous().span;
    ExprPtr val = parseExpression();
    expectTerminator("Expected newline or ';' after 'throw' statement");
    return std::make_unique<ThrowStmt>(span, std::move(val));
}

StmtPtr Parser::parseImportStmt() {
    SourceSpan span = previous().span;
    const Token& pathTok = consume(TokenType::STRING_LITERAL, "Expected module path string after 'import'");
    std::string alias;
    if (match(TokenType::KW_AS)) {
        const Token& aliasTok = consume(TokenType::IDENTIFIER, "Expected alias identifier after 'as'");
        alias = aliasTok.lexeme;
    }
    expectTerminator("Expected newline or ';' after 'import' statement");
    return std::make_unique<ImportStmt>(span, pathTok.lexeme, std::move(alias));
}

StmtPtr Parser::parseExportStmt() {
    SourceSpan span = previous().span;
    if (match(TokenType::KW_LET)) {
        auto decl = parseLetStmt(false);
        std::string sym = static_cast<LetStmt*>(decl.get())->name;
        return std::make_unique<ExportStmt>(span, std::move(decl), std::move(sym));
    }
    if (match(TokenType::KW_CONST)) {
        auto decl = parseLetStmt(true);
        std::string sym = static_cast<LetStmt*>(decl.get())->name;
        return std::make_unique<ExportStmt>(span, std::move(decl), std::move(sym));
    }
    if (match(TokenType::KW_DEF)) {
        auto decl = parseDefStmt();
        std::string sym = static_cast<DefStmt*>(decl.get())->name;
        return std::make_unique<ExportStmt>(span, std::move(decl), std::move(sym));
    }
    if (match(TokenType::KW_STRUCT)) {
        auto decl = parseStructStmt();
        std::string sym = static_cast<StructStmt*>(decl.get())->name;
        return std::make_unique<ExportStmt>(span, std::move(decl), std::move(sym));
    }
    const Token& symTok = consume(TokenType::IDENTIFIER, "Expected declaration or identifier after 'export'");
    expectTerminator("Expected newline or ';' after 'export' statement");
    return std::make_unique<ExportStmt>(span, nullptr, symTok.lexeme);
}

std::unique_ptr<BlockStmt> Parser::parseBlockStmt() {
    DepthGuard guard(*this, peek().span);
    const Token& openBrace = consume(TokenType::LBRACE, "Expected '{'");
    std::vector<StmtPtr> statements;
    skipTerminators();

    while (!isAtEnd() && !check(TokenType::RBRACE)) {
        size_t before = current_;
        try {
            if (auto stmt = parseStatement()) {
                statements.push_back(std::move(stmt));
            }
        } catch (const SyncException&) {
            synchronize();
        } catch (const DragonError& err) {
            errors_.push_back(err);
            synchronize();
        }
        skipTerminators();
        if (current_ == before && !isAtEnd() && !check(TokenType::RBRACE)) {
            recordError(peek().span, "Unexpected token '" + peek().lexeme + "'");
            advance();
        }
    }

    consume(TokenType::RBRACE, "Expected '}' after block");
    return std::make_unique<BlockStmt>(openBrace.span, std::move(statements));
}

StmtPtr Parser::parseExprStmt() {
    SourceSpan span = peek().span;
    ExprPtr expr = parseExpression();
    expectTerminator("Expected newline or ';' after expression");
    return std::make_unique<ExprStmt>(span, std::move(expr));
}

ExprPtr Parser::parseExpression() {
    DepthGuard guard(*this, peek().span);
    return parseAssignment();
}

ExprPtr Parser::parseAssignment() {
    ExprPtr left = parseLogicalOr();
    if (matchAny({TokenType::EQUAL, TokenType::PLUS_EQUAL, TokenType::MINUS_EQUAL,
                  TokenType::STAR_EQUAL, TokenType::SLASH_EQUAL, TokenType::PERCENT_EQUAL})) {
        Token opTok = previous();
        DepthGuard guard(*this, opTok.span);
        skipNewlines();
        ExprPtr value = parseAssignment();
        return std::make_unique<AssignExpr>(opTok.span, std::move(left), opTok.lexeme, std::move(value));
    }
    return left;
}

ExprPtr Parser::parseLogicalOr() {
    ExprPtr expr = parseLogicalAnd();
    size_t chainDepth = 0;
    while (match(TokenType::OR_OR)) {
        SourceSpan opSpan = previous().span;
        if (depth_ + (++chainDepth) >= maxDepth_) {
            throw DragonError(ErrorCategory::Syntax, opSpan,
                              "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
        }
        skipNewlines();
        ExprPtr right = parseLogicalAnd();
        expr = std::make_unique<LogicalExpr>(opSpan, std::move(expr), "||", std::move(right));
    }
    return expr;
}

ExprPtr Parser::parseLogicalAnd() {
    ExprPtr expr = parseEquality();
    size_t chainDepth = 0;
    while (match(TokenType::AND_AND)) {
        SourceSpan opSpan = previous().span;
        if (depth_ + (++chainDepth) >= maxDepth_) {
            throw DragonError(ErrorCategory::Syntax, opSpan,
                              "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
        }
        skipNewlines();
        ExprPtr right = parseEquality();
        expr = std::make_unique<LogicalExpr>(opSpan, std::move(expr), "&&", std::move(right));
    }
    return expr;
}

ExprPtr Parser::parseEquality() {
    ExprPtr expr = parseComparison();
    size_t chainDepth = 0;
    while (matchAny({TokenType::EQUAL_EQUAL, TokenType::BANG_EQUAL})) {
        Token opTok = previous();
        if (depth_ + (++chainDepth) >= maxDepth_) {
            throw DragonError(ErrorCategory::Syntax, opTok.span,
                              "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
        }
        skipNewlines();
        ExprPtr right = parseComparison();
        expr = std::make_unique<BinaryExpr>(opTok.span, std::move(expr), opTok.lexeme, std::move(right));
    }
    return expr;
}

ExprPtr Parser::parseComparison() {
    ExprPtr expr = parseTerm();
    size_t chainDepth = 0;
    while (matchAny({TokenType::LESS, TokenType::LESS_EQUAL, TokenType::GREATER,
                     TokenType::GREATER_EQUAL, TokenType::KW_IN})) {
        Token opTok = previous();
        if (depth_ + (++chainDepth) >= maxDepth_) {
            throw DragonError(ErrorCategory::Syntax, opTok.span,
                              "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
        }
        skipNewlines();
        ExprPtr right = parseTerm();
        expr = std::make_unique<BinaryExpr>(opTok.span, std::move(expr), opTok.lexeme, std::move(right));
    }
    return expr;
}

ExprPtr Parser::parseTerm() {
    ExprPtr expr = parseFactor();
    size_t chainDepth = 0;
    while (matchAny({TokenType::PLUS, TokenType::MINUS})) {
        Token opTok = previous();
        if (depth_ + (++chainDepth) >= maxDepth_) {
            throw DragonError(ErrorCategory::Syntax, opTok.span,
                              "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
        }
        skipNewlines();
        ExprPtr right = parseFactor();
        expr = std::make_unique<BinaryExpr>(opTok.span, std::move(expr), opTok.lexeme, std::move(right));
    }
    return expr;
}

ExprPtr Parser::parseFactor() {
    ExprPtr expr = parseUnary();
    size_t chainDepth = 0;
    while (matchAny({TokenType::STAR, TokenType::SLASH, TokenType::PERCENT})) {
        Token opTok = previous();
        if (depth_ + (++chainDepth) >= maxDepth_) {
            throw DragonError(ErrorCategory::Syntax, opTok.span,
                              "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
        }
        skipNewlines();
        ExprPtr right = parseUnary();
        expr = std::make_unique<BinaryExpr>(opTok.span, std::move(expr), opTok.lexeme, std::move(right));
    }
    return expr;
}

ExprPtr Parser::parseUnary() {
    if (matchAny({TokenType::BANG, TokenType::MINUS, TokenType::PLUS})) {
        Token opTok = previous();
        DepthGuard guard(*this, opTok.span);
        ExprPtr operand = parseUnary();
        return std::make_unique<UnaryExpr>(opTok.span, opTok.lexeme, std::move(operand));
    }
    return parsePostfix();
}

ExprPtr Parser::parsePostfix() {
    ExprPtr expr = parsePrimary();
    size_t chainDepth = 0;

    while (true) {
        if (match(TokenType::LPAREN)) {
            SourceSpan callSpan = previous().span;
            if (depth_ + (++chainDepth) >= maxDepth_) {
                throw DragonError(ErrorCategory::Syntax, callSpan,
                                  "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
            }
            std::vector<ExprPtr> args;
            if (!check(TokenType::RPAREN)) {
                do {
                    args.push_back(parseExpression());
                } while (match(TokenType::COMMA));
            }
            consume(TokenType::RPAREN, "Expected ')' after arguments");
            expr = std::make_unique<CallExpr>(callSpan, std::move(expr), std::move(args));
        } else if (match(TokenType::LBRACKET)) {
            SourceSpan idxSpan = previous().span;
            if (depth_ + (++chainDepth) >= maxDepth_) {
                throw DragonError(ErrorCategory::Syntax, idxSpan,
                                  "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
            }
            if (match(TokenType::COLON)) {
                ExprPtr endExpr = check(TokenType::RBRACKET) ? nullptr : parseExpression();
                consume(TokenType::RBRACKET, "Expected ']' after slice");
                expr = std::make_unique<SliceExpr>(idxSpan, std::move(expr), nullptr, std::move(endExpr));
            } else {
                ExprPtr firstExpr = parseExpression();
                if (match(TokenType::COLON)) {
                    ExprPtr endExpr = check(TokenType::RBRACKET) ? nullptr : parseExpression();
                    consume(TokenType::RBRACKET, "Expected ']' after slice");
                    expr = std::make_unique<SliceExpr>(idxSpan, std::move(expr), std::move(firstExpr), std::move(endExpr));
                } else {
                    consume(TokenType::RBRACKET, "Expected ']' after index");
                    expr = std::make_unique<IndexExpr>(idxSpan, std::move(expr), std::move(firstExpr));
                }
            }
        } else if (match(TokenType::DOT)) {
            SourceSpan dotSpan = previous().span;
            if (depth_ + (++chainDepth) >= maxDepth_) {
                throw DragonError(ErrorCategory::Syntax, dotSpan,
                                  "Maximum parser nesting depth (" + std::to_string(maxDepth_) + ") exceeded");
            }
            const Token& memTok = consume(TokenType::IDENTIFIER, "Expected member name after '.'");
            expr = std::make_unique<MemberExpr>(dotSpan, std::move(expr), memTok.lexeme);
        } else {
            break;
        }
    }

    return expr;
}

ExprPtr Parser::parseMapLiteral() {
    SourceSpan span = previous().span;
    std::vector<std::pair<ExprPtr, ExprPtr>> entries;
    skipNewlines();
    if (!check(TokenType::RBRACE)) {
        do {
            skipNewlines();
            if (check(TokenType::RBRACE)) break;
            ExprPtr key = parseExpression();
            consume(TokenType::COLON, "Expected ':' between map key and value");
            skipNewlines();
            ExprPtr val = parseExpression();
            entries.emplace_back(std::move(key), std::move(val));
            skipNewlines();
        } while (match(TokenType::COMMA));
    }
    skipNewlines();
    consume(TokenType::RBRACE, "Expected '}' after map literal");
    return std::make_unique<MapExpr>(span, std::move(entries));
}

ExprPtr Parser::parseFnExpr() {
    SourceSpan span = previous().span;
    consume(TokenType::LPAREN, "Expected '(' after 'fn'");
    std::vector<ParamSpec> params = parseParamList();
    consume(TokenType::RPAREN, "Expected ')' after parameter list");

    std::shared_ptr<BlockStmt> body;
    if (match(TokenType::ARROW)) {
        SourceSpan arrowSpan = previous().span;
        ExprPtr retVal = parseExpression();
        std::vector<StmtPtr> stmts;
        stmts.push_back(std::make_unique<ReturnStmt>(arrowSpan, std::move(retVal)));
        body = std::make_shared<BlockStmt>(arrowSpan, std::move(stmts));
    } else {
        skipNewlines();
        body = std::shared_ptr<BlockStmt>(parseBlockStmt());
    }
    return std::make_unique<FnExpr>(span, std::move(params), std::move(body));
}

ExprPtr Parser::parseInterpString() {
    Token first = previous();
    std::vector<std::string> literals;
    std::vector<ExprPtr> exprs;
    literals.push_back(first.lexeme);

    while (true) {
        exprs.push_back(parseExpression());
        if (match(TokenType::STRING_INTERP_MID)) {
            literals.push_back(previous().lexeme);
        } else if (match(TokenType::STRING_INTERP_END)) {
            literals.push_back(previous().lexeme);
            break;
        } else {
            recordError(peek().span, "Expected closing '}' or continuation in interpolated string");
            throw SyncException("Malformed interpolated string");
        }
    }
    return std::make_unique<InterpStringExpr>(first.span, std::move(literals), std::move(exprs));
}

ExprPtr Parser::parsePrimary() {
    if (match(TokenType::INT_LITERAL)) {
        Token tok = previous();
        try {
            int64_t val = std::stoll(tok.lexeme);
            return std::make_unique<LiteralExpr>(tok.span, val);
        } catch (const std::out_of_range&) {
            recordError(tok.span, "Integer literal out of 64-bit signed range: " + tok.lexeme);
            throw SyncException("Integer literal overflow");
        }
    }

    if (match(TokenType::FLOAT_LITERAL)) {
        Token tok = previous();
        try {
            double val = std::stod(tok.lexeme);
            return std::make_unique<LiteralExpr>(tok.span, val);
        } catch (const std::out_of_range&) {
            recordError(tok.span, "Floating-point literal out of range: " + tok.lexeme);
            throw SyncException("Float literal overflow");
        }
    }

    if (match(TokenType::STRING_LITERAL)) {
        Token tok = previous();
        return std::make_unique<LiteralExpr>(tok.span, tok.lexeme);
    }

    if (match(TokenType::STRING_INTERP_BEGIN)) {
        return parseInterpString();
    }

    if (match(TokenType::KW_TRUE)) {
        return std::make_unique<LiteralExpr>(previous().span, true);
    }

    if (match(TokenType::KW_FALSE)) {
        return std::make_unique<LiteralExpr>(previous().span, false);
    }

    if (match(TokenType::KW_NULL)) {
        return std::make_unique<LiteralExpr>(previous().span, std::monostate{});
    }

    if (match(TokenType::KW_THIS)) {
        return std::make_unique<ThisExpr>(previous().span);
    }

    if (match(TokenType::IDENTIFIER)) {
        Token tok = previous();
        return std::make_unique<IdentifierExpr>(tok.span, tok.lexeme);
    }

    if (match(TokenType::KW_FN)) {
        return parseFnExpr();
    }

    if (match(TokenType::LBRACE)) {
        return parseMapLiteral();
    }

    if (match(TokenType::LBRACKET)) {
        SourceSpan listSpan = previous().span;
        std::vector<ExprPtr> elements;
        if (!check(TokenType::RBRACKET)) {
            do {
                if (check(TokenType::RBRACKET)) {
                    break;
                }
                elements.push_back(parseExpression());
            } while (match(TokenType::COMMA));
        }
        consume(TokenType::RBRACKET, "Expected ']' after list elements");
        return std::make_unique<ListExpr>(listSpan, std::move(elements));
    }

    if (match(TokenType::LPAREN)) {
        SourceSpan openSpan = previous().span;
        ExprPtr inner = parseExpression();
        consume(TokenType::RPAREN, "Expected ')' after expression");
        return std::make_unique<GroupingExpr>(openSpan, std::move(inner));
    }

    recordError(peek().span, "Expected expression, found '" + peek().lexeme + "'");
    throw SyncException("Expected expression");
}

Program parse(const std::vector<Token>& tokens, size_t maxDepth) {
    Parser parser(tokens, maxDepth);
    return parser.parse();
}

} // namespace dragon
