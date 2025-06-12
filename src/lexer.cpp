#include "lexer.h"
#include <cctype>

static bool isKeyword(const std::string& word) {          // Function to check if a word is a keyword

    //keywords in Dragon language :
    return word == "say" || word == "let" || word == "if";         
}

std::vector<Token> tokenize(const std::string& code) {     // Function to tokenize the input code string
    std::vector<Token> tokens;
    size_t i = 0;
    while (i < code.size()) {
        char c = code[i];

        if (isspace(c)) {                                 // Skip whitespace characters
            i++;
            continue;
        }

        if (isalpha(c)) {                                 // If the character is an alphabet, it could be a keyword or identifier
            size_t start = i;
            while (i < code.size() && (isalnum(code[i]) || code[i] == '_')) {
                i++;
            }
            std::string word = code.substr(start, i - start);
            Token token;
            token.type = isKeyword(word) ? TokenType::KEYWORD : TokenType::IDENTIFIER;
            token.value = word;
            tokens.push_back(token);
            continue;
        }

        if (c == '"') {                                   // If the character is a double quote, it indicates the start of a string literal
            i++;
            size_t start = i;
            while (i < code.size() && code[i] != '"') {
                i++;
            }
            if (i >= code.size()) {
                throw std::runtime_error("Unterminated string literal");    // Error handling for unterminated string literal
            }
            std::string str = code.substr(start, i - start);
            i++;
            tokens.push_back({TokenType::STRING, str});                // make a token for the string literal
            continue; 
        }

        if (isdigit(c)) {                                   // If the character is a digit, it indicates the start of a number
            size_t start = i;
            while (i < code.size() && isdigit(code[i])) {
                i++;
            }
            tokens.push_back({TokenType::NUMBER, code.substr(start, i - start)});      // make a token for the number
            continue;
        }

        switch (c) {                                       // Handle single-character tokens
            case '=': tokens.push_back({TokenType::EQUAL, "="}); break;                      
            case '+': tokens.push_back({TokenType::OPERATOR, "+"}); break;
            case '-': tokens.push_back({TokenType::OPERATOR, "-"}); break;
            case '*': tokens.push_back({TokenType::OPERATOR, "*"}); break;
            case '/': tokens.push_back({TokenType::OPERATOR, "/"}); break;
            case '(': tokens.push_back({TokenType::LPAREN, "("}); break;
            case ')': tokens.push_back({TokenType::RPAREN, ")"}); break;
            case '{': tokens.push_back({TokenType::LBRACE, "{"}); break;
            case '}': tokens.push_back({TokenType::RBRACE, "}"}); break;
            case ',': tokens.push_back({TokenType::COMMA, ","}); break;
            default: break;
        }
        i++;
    }
    tokens.push_back({TokenType::END_OF_FILE, ""});              // Add an end-of-file token to indicate the end of the input
    return tokens;                                               // Return the vector of tokens
}     
