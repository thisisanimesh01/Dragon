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
        case TokenType::KW_SAY:
        case TokenType::KW_IF:
        case TokenType::KW_WHILE:
        case TokenType::KW_FOR:
        case TokenType::KW_DEF:
        case TokenType::KW_RETURN:
        case TokenType::KW_BREAK:
        case TokenType::KW_CONTINUE:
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

    if (match(TokenType::KW_LET)) return parseLetStmt();
    if (match(TokenType::KW_SAY)) return parseSayStmt();
    if (match(TokenType::KW_IF)) return parseIfStmt();
    if (match(TokenType::KW_WHILE)) return parseWhileStmt();
    if (match(TokenType::KW_FOR)) return parseForStmt();
    if (match(TokenType::KW_DEF)) return parseDefStmt();
    if (match(TokenType::KW_RETURN)) return parseReturnStmt();
    if (match(TokenType::KW_BREAK)) return parseBreakStmt();
    if (match(TokenType::KW_CONTINUE)) return parseContinueStmt();
    if (check(TokenType::LBRACE)) return parseBlockStmt();

    return parseExprStmt();
}

StmtPtr Parser::parseLetStmt() {
    SourceSpan span = previous().span;
    const Token& nameTok = consume(TokenType::IDENTIFIER, "Expected variable name after 'let'");
    consume(TokenType::EQUAL, "Expected '=' after variable name");
    skipNewlines();
    ExprPtr init = parseExpression();
    expectTerminator("Expected newline or ';' after 'let' statement");
    return std::make_unique<LetStmt>(span, nameTok.lexeme, std::move(init));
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

StmtPtr Parser::parseDefStmt() {
    SourceSpan span = previous().span;
    const Token& nameTok = consume(TokenType::IDENTIFIER, "Expected function name after 'def'");
    consume(TokenType::LPAREN, "Expected '(' after function name");

    std::vector<std::string> params;
    if (!check(TokenType::RPAREN)) {
        do {
            const Token& paramTok = consume(TokenType::IDENTIFIER, "Expected parameter name");
            params.push_back(paramTok.lexeme);
        } while (match(TokenType::COMMA));
    }
    consume(TokenType::RPAREN, "Expected ')' after parameter list");
    skipNewlines();

    auto uniqueBody = parseBlockStmt();
    std::shared_ptr<BlockStmt> sharedBody(std::move(uniqueBody));
    return std::make_unique<DefStmt>(span, nameTok.lexeme, std::move(params), std::move(sharedBody));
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
    if (match(TokenType::EQUAL)) {
        SourceSpan eqSpan = previous().span;
        DepthGuard guard(*this, eqSpan);
        skipNewlines();
        ExprPtr value = parseAssignment();
        return std::make_unique<AssignExpr>(eqSpan, std::move(left), std::move(value));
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
    while (matchAny({TokenType::LESS, TokenType::LESS_EQUAL, TokenType::GREATER, TokenType::GREATER_EQUAL})) {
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
            ExprPtr indexExpr = parseExpression();
            consume(TokenType::RBRACKET, "Expected ']' after index");
            expr = std::make_unique<IndexExpr>(idxSpan, std::move(expr), std::move(indexExpr));
        } else {
            break;
        }
    }

    return expr;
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

    if (match(TokenType::KW_TRUE)) {
        return std::make_unique<LiteralExpr>(previous().span, true);
    }

    if (match(TokenType::KW_FALSE)) {
        return std::make_unique<LiteralExpr>(previous().span, false);
    }

    if (match(TokenType::KW_NULL)) {
        return std::make_unique<LiteralExpr>(previous().span, std::monostate{});
    }

    if (match(TokenType::IDENTIFIER)) {
        Token tok = previous();
        return std::make_unique<IdentifierExpr>(tok.span, tok.lexeme);
    }

    if (match(TokenType::LBRACKET)) {
        SourceSpan listSpan = previous().span;
        std::vector<ExprPtr> elements;
        if (!check(TokenType::RBRACKET)) {
            do {
                if (check(TokenType::RBRACKET)) {
                    break; // allow trailing comma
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
