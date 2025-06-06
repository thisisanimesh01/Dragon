#include "parser.h"
#include <stdexcept>

std::vector<ASTNode> parse(const std::vector<Token>& tokens) {
    std::vector<ASTNode> ast;
    size_t i = 0;

    while (i < tokens.size()) {
        const Token& token = tokens[i];

        if (token.type == TokenType::KEYWORD) {
            if (token.value == "say") {
                if (i + 1 < tokens.size()) {
                    const Token& next = tokens[i + 1];
                    if (next.type == TokenType::STRING) {
                        ASTNode node;
                        node.type = NodeType::SAY_STATEMENT;
                        node.value = next.value;
                        ast.push_back(node);
                        i += 2;
                    } else if (next.type == TokenType::IDENTIFIER) {
                        ASTNode node;
                        node.type = NodeType::SAY_STATEMENT;
                        node.value = next.value; // variable name
                        ast.push_back(node);
                        i += 2;
                    } else {
                        throw std::runtime_error("Expected string or identifier after 'say'");
                    }
                } else {
                    throw std::runtime_error("Unexpected end after 'say'");
                }
            }
            else if (token.value == "let") {
                // Expect: let <identifier> = <string or identifier>
                if (i + 4 <= tokens.size()) {
                    const Token& varName = tokens[i + 1];
                    const Token& equalSign = tokens[i + 2];
                    const Token& expr = tokens[i + 3];
                    if (varName.type != TokenType::IDENTIFIER)
                        throw std::runtime_error("Expected identifier after 'let'");
                    if (equalSign.type != TokenType::EQUAL)
                        throw std::runtime_error("Expected '=' after variable name");
                    if (expr.type != TokenType::STRING && expr.type != TokenType::IDENTIFIER)
                        throw std::runtime_error("Expected string or identifier after '='");

                    ASTNode node;
                    node.type = NodeType::LET_STATEMENT;
                    node.value = varName.value;    // variable name
                    node.expression = expr.value;  // assigned value
                    ast.push_back(node);

                    i += 4;
                } else {
                    throw std::runtime_error("Incomplete let statement");
                }
            }
            else {
                i++;
            }
        } else {
            i++;
        }
    }

    return ast;
}
