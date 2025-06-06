#ifndef DRAGON_PARSER_H
#define DRAGON_PARSER_H

#include "lexer.h"
#include <vector>
#include <string>

enum class NodeType {
    SAY_STATEMENT,
    LET_STATEMENT,
    IDENTIFIER_EXPRESSION,
    STRING_LITERAL
};

struct ASTNode {
    NodeType type;
    std::string value;      // For let: variable name or string literal or identifier
    std::string expression; // For let: expression value (string or identifier)
};

std::vector<ASTNode> parse(const std::vector<Token>& tokens);

#endif
