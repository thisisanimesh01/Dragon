#include "interpreter.h"
#include <iostream>
#include <unordered_map>         //include for unordered_map to store variables and their values

void interpret(const std::vector<ASTNode>& ast) {         
    std::cout << "Welcome to Dragon 🐉\n" << std::endl; // Welcome message for the user , shown on the output screen 

    std::unordered_map<std::string, std::string> variables;       // unordered_map to store variables and their values

    for (const auto& node : ast) {              // iterate through each AST node and perform the corresponding actions based on the node type
        if (node.type == NodeType::SAY_STATEMENT) {                  // if the node type is a say statement, we will print the value to the console
            if (!node.value.empty()) {
                std::cout << node.value << std::endl;           // print the value of the say statement
            } else if (!node.name.empty()) {                                // if the node has a name (identifier), we will print the value of the variable
                if (variables.find(node.name) != variables.end()) {       // check the existance of variable in the map
                    std::cout << variables[node.name] << std::endl;              // check if the variable exists in the map and print its value
                } else {
                    std::cerr << "Undefined variable: " << node.name << std::endl;         // if the variable does not exist, print an error message
                }
            }
        }

        else if (node.type == NodeType::LET_STATEMENT) {             // if the node type is a let statement, we will store the variable in the map
            variables[node.name] = node.value;           // store the variable name and value in the unordered_map
        }
    }
}
