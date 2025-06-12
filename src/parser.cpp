#include "parser.h"
#include <stdexcept>

std::vector<ASTNode> parse(const std::vector<Token>& tokens) {            // Function to parse the tokens and return an AST (Abstract Syntax Tree)
    std::vector<ASTNode> ast;
    size_t i = 0;                            // Initialize the index to 0 to start parsing from the beginning of the tokens

    // Iterate through the tokens to build the AST

    while (i < tokens.size()) {
        const Token& token = tokens[i];

        if (token.type == TokenType::KEYWORD && token.value == "say") {        // If the token is a keyword 'say', we expect a string or identifier to follow
            i++;
            while (i < tokens.size() && tokens[i].type != TokenType::STRING && tokens[i].type != TokenType::IDENTIFIER) {
                i++;
            }
            if (i < tokens.size()) {                        // If we found a string or identifier after 'say', we create a say statement node
                ASTNode node;
                node.type = NodeType::SAY_STATEMENT;
                node.value = tokens[i].value;
                ast.push_back(node);                         // Add the node to the AST
               
                i++;
            } else {
                throw std::runtime_error("Expected value after 'say'");
            }
        } else if (token.type == TokenType::KEYWORD && token.value == "let") {         // If the token is a keyword 'let', we expect an identifier and an assignment to follow
            i++;
            if (i < tokens.size() && tokens[i].type == TokenType::IDENTIFIER) {
                std::string name = tokens[i].value;
                i++;
                if (i < tokens.size() && tokens[i].type == TokenType::EQUAL) {
                    i++;
                    if (i < tokens.size() && (tokens[i].type == TokenType::NUMBER || tokens[i].type == TokenType::STRING)) {    // If the next token is a number or string, we create a let statement node
                        ASTNode node;
                        node.type = NodeType::LET_STATEMENT;
                        node.name = name;
                        node.value = tokens[i].value;
                        ast.push_back(node);
                        i++;
                    } else {
                        throw std::runtime_error("Expected value after '='");           // Error handling for missing value after '='
                    }
                } else {
                    throw std::runtime_error("Expected '=' after identifier");          // Error handling for missing '=' after identifier
                }
            } else {
                throw std::runtime_error("Expected identifier after 'let'");             // Error handling for missing identifier after 'let'
            }        
        } else {
            i++;       
            // If the token is not a recognized keyword, we simply skip it. This allows for future extensions where we might want to handle other types of statements or expressions.
            // This is a placeholder for future extensions, where we might want to handle other types of statements or expressions.
            // For now, we just skip unrecognized tokens to avoid parsing errors.
            // In a more complete implementation, we would handle other types of statements or expressions here.
        }
    }
    return ast;
}
