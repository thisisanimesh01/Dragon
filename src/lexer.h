#ifndef DRAGON_LEXER_H
#define DRAGON_LEXER_H

#include <string>
#include <vector>

enum class TokenType {   // enumeration to represent different types of tokens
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

struct Token {        // structure to represent a token with its type and value
    TokenType type;
    std::string value;
};

std::vector<Token> tokenize(const std::string& code);         // Function to tokenize the input code string

#endif          

