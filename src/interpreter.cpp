#include "interpreter.h"
#include <iostream>
#include <unordered_map>

void interpret(const std::vector<ASTNode>& ast) {
    std::unordered_map<std::string, std::string> variables;

    for (const auto& node : ast) {
        switch (node.type) {
            case NodeType::LET_STATEMENT:
                // Store the variable
                variables[node.value] = node.expression;
                break;

            case NodeType::SAY_STATEMENT:
                // Print string literal or variable value
                if (variables.find(node.value) != variables.end()) {
                    std::cout << variables[node.value] << std::endl;
                } else {
                    // print node.value directly (string literal)
                    std::cout << node.value << std::endl;
                }
                break;

            default:
                break;
        }
    }
}
