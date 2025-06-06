#include "lexer.h"
#include <cctype>

static bool isKeyword(const std::string& word) {
    return word == "say" || word == "let" || word == "if"; 
}

std::vector<Token> tokenize(const std::string& code) {
    std::vector<Token> tokens;
    size_t i = 0;
    while (i < code.size()) {
        char c = code[i];

        if (isspace(c)) {
            i++;
            continue;
        }

        // Keywords && identifiers
        if (isalpha(c)) {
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

        // Strings "..."
        if (c == '"') {
            i++;
            size_t start = i;
            while (i < code.size() && code[i] != '"') {
                i++;
            }
            std::string str = code.substr(start, i - start);
            i++; 
            tokens.push_back({TokenType::STRING, str});
            continue;
        }

        // Numbers
        if (isdigit(c)) {
            size_t start = i;
            while (i < code.size() && isdigit(code[i])) {
                i++;
            }
            tokens.push_back({TokenType::NUMBER, code.substr(start, i - start)});
            continue;
        }

        // Operators and punctuation
        switch (c) {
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
            default:
                // skip unknown char for now
                break;
        }
        i++;
    }
    tokens.push_back({TokenType::END_OF_FILE, ""});
    return tokens;
}
