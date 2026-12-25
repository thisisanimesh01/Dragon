#ifndef DRAGON_LEXER_H
#define DRAGON_LEXER_H

#include "diagnostic.h"
#include <string>
#include <vector>

namespace dragon {

enum class TokenType {
    // Keywords
    KW_LET,
    KW_SAY,
    KW_IF,
    KW_ELSE,
    KW_WHILE,
    KW_FOR,
    KW_IN,
    KW_DEF,
    KW_RETURN,
    KW_BREAK,
    KW_CONTINUE,
    KW_TRUE,
    KW_FALSE,
    KW_NULL,

    // Identifiers & Literals
    IDENTIFIER,
    INT_LITERAL,
    FLOAT_LITERAL,
    STRING_LITERAL,

    // Operators
    PLUS,
    MINUS,
    STAR,
    SLASH,
    PERCENT,
    EQUAL,
    EQUAL_EQUAL,
    BANG,
    BANG_EQUAL,
    LESS,
    LESS_EQUAL,
    GREATER,
    GREATER_EQUAL,
    AND_AND,
    OR_OR,

    // Delimiters
    LPAREN,
    RPAREN,
    LBRACE,
    RBRACE,
    LBRACKET,
    RBRACKET,
    COMMA,
    SEMICOLON,
    NEWLINE,

    END_OF_FILE
};

struct Token {
    TokenType type;
    std::string lexeme;
    SourceSpan span;
};

std::string tokenTypeName(TokenType type);
std::string formatTokens(const std::vector<Token>& tokens);

class Lexer {
public:
    explicit Lexer(std::string source, std::string filename = "<input>");
    std::vector<Token> tokenize();

private:
    std::string source_;
    std::string filename_;
    size_t pos_ = 0;
    size_t line_ = 1;
    size_t col_ = 1;
    int parenBracketDepth_ = 0;

    bool isAtEnd() const;
    char peek() const;
    char peekNext() const;
    char advance();
    SourceSpan makeSpan(size_t startOffset, size_t startLine, size_t startCol) const;

    void skipHorizontalWhitespace();
    void skipLineComment();
    Token scanIdentifierOrKeyword();
    Token scanNumber();
    Token scanString();
};

std::vector<Token> tokenize(const std::string& code, const std::string& filename = "<input>");

} // namespace dragon

#endif // DRAGON_LEXER_H
