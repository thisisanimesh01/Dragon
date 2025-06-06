#ifndef DRAGON_LEXER_H
#define DRAGON_LEXER_H

#include <string>
#include <vector>

enum class TokenType {
    KEYWORD,
    IDENTIFIER,
    STRING,
    NUMBER,
    OPERATOR,
    LPAREN,
    RPAREN,
    LBRACE,
    RBRACE,
    COMMA,
    EQUAL,
    END_OF_FILE
};

struct Token {
    TokenType type;
    std::string value;
};

std::vector<Token> tokenize(const std::string& code);

#endif
