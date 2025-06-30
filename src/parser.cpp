#include "parser.h" 
#include <stdexcept>         // include for runtime_error exception handling

std::vector<ASTNode> parse(const std::vector<Token>& tokens) {     // function to parse the tokens and return an AST (Abstract Syntax Tree)
    std::vector<ASTNode> ast;       // vector to hold the AST nodes
    size_t i = 0;     // index to iterate through the tokens
    while (i < tokens.size()) {              
        const Token& token = tokens[i];         // get the current token

        if (token.type == TokenType::KEYWORD && token.value == "say") {      // if the token is a keyword "say", we will create a say statement node
            if (i + 1 < tokens.size()) {                   // check if there is a next token after "say"
                const Token& next = tokens[i + 1];         // get the next token after "say"
                ASTNode node;

                if (next.type == TokenType::STRING) {               // if the next token is a string, we will create a say statement node with the string value
                    node.type = NodeType::SAY_STATEMENT;
                    node.value = next.value;                    // assign the string value to the node
                    ast.push_back(node);                      // add the node to the AST
                    i += 2;           // increment the index by 2 to skip the "say" and string tokens
                }                  
                else if (next.type == TokenType::IDENTIFIER) {                // if the next token is an identifier, we will create a say statement node with the identifier name
                    node.type = NodeType::SAY_STATEMENT;
                    node.name = next.value;               // assign the identifier name to the node
                    ast.push_back(node);               
                    i += 2;
                } 
                else {
                    throw std::runtime_error("Invalid say statement");          // if the next token is neither a string nor an identifier, throw an error
                }
            }
        }

        else if (token.type == TokenType::KEYWORD && token.value == "let") {             // if the token is a keyword "let", we will create a let statement node
            if (i + 3 < tokens.size()) {
                const Token& varName = tokens[i + 1];           // get the variable name token
                const Token& equalSign = tokens[i + 2];            // get the equal sign token
                const Token& varValue = tokens[i + 3];         // get the variable value token

                if (varName.type != TokenType::IDENTIFIER || equalSign.type != TokenType::EQUAL) {           // check if the variable name is an identifier and the equal sign is present
                    throw std::runtime_error("Invalid let syntax");                         // if not, throw an error
                }

                ASTNode node;                    // create a let statement node
                node.type = NodeType::LET_STATEMENT;                         // set the node type to let statement
                node.name = varName.value;                    // assign the variable name to the node
                node.value = varValue.value;                  // assign the variable value to the node
                ast.push_back(node);           
                i += 4;                                        // increment the index by 4 to skip the "let", variable name, equal sign, and variable value tokens
            } else {
                throw std::runtime_error("Incomplete let statement");            // if there are not enough tokens for a complete let statement, throw an error
            }
        }

        else {
            i++;         // if the token is not a "say" or "let" statement, just increment the index to skip it
        }
    }

    return ast;
}
