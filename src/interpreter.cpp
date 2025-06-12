#include "interpreter.h"
#include <iostream>
#include <unordered_map>

void interpret(const std::vector<ASTNode>& ast) {
    std::cout << "Welcome to Dragon 🐉\n" << std::endl; // Welcome message for the user , shown on the output screen 

    std::unordered_map<std::string, std::string> variables;

    for (const auto& node : ast) {                               // Iterate through each AST node which is a part of the AST(Abstract Syntax Tree)

        // Check the type of the node and perform the corresponding action on it
        
        if (node.type == NodeType::SAY_STATEMENT) {               // If the node is SAY STATEMENT, print the value which is a string or a variable
            if (variables.find(node.value) != variables.end()) {
                std::cout << variables[node.value] << std::endl; 
            } else {
                std::cout << node.value << std::endl;            // Otherwise, print the value directly
            }
        } else if (node.type == NodeType::LET_STATEMENT) {        // If the node is LET STATEMENT, store the variable in the map in the form of a key-value pair 
            variables[node.name] = node.value;                   // Store the variable in the map
        }
    }
}
