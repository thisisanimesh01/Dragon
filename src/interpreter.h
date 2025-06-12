#ifndef DRAGON_INTERPRETER_H
#define DRAGON_INTERPRETER_H

#include "parser.h"
#include <vector>

void interpret(const std::vector<ASTNode>& ast);           // Function to interpret the AST and execute the statements
  // This function will iterate through the AST nodes and perform the corresponding actions based on the node type.
  // It will handle say statements by printing the value to the console and let statements by storing variables in a map.
#endif     

