#ifndef DRAGON_INTERPRETER_H
#define DRAGON_INTERPRETER_H

#include "parser.h"
#include <vector>

void interpret(const std::vector<ASTNode>& ast);

#endif
