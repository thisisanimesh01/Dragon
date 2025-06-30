#ifndef DRAGON_PARSER_H
#define DRAGON_PARSER_H

#include "lexer.h"
#include <vector>
#include <string>

enum class NodeType {              // Enumeration to represent different types of AST nodes
    SAY_STATEMENT,                // Node type for say statements
    LET_STATEMENT ,             // Node type for let statements
    Identifier,                   // Node type for identifiers (variables)
    // we'll add  more node types as needed
};

struct ASTNode {                // structure to represent an AST node with its type, name, and value
    NodeType type;              // Type of the node (say or let statement)
    std::string name;           // Name of the variable (for let statements)
    std::string value;          // Value of the node (for say statements or variable values in let statements)

    
};

std::vector<ASTNode> parse(const std::vector<Token>& tokens);         // Function to parse the tokens and return an AST (Abstract Syntax Tree)

#endif

