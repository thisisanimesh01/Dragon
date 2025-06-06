#include <iostream>
#include <fstream>
#include <sstream>
#include <string>

#include "lexer.h"
#include "parser.h"
#include "interpreter.h"

int main(int argc, char* argv[]) {
    
    std::cout << "Welcome to Dragon Language!\n\n";

    if (argc < 2) {
        std::cerr << "Usage: dragon <file.drn>\n";
        return 1;
    }

    std::ifstream file(argv[1]);
    if (!file.is_open()) {
        std::cerr << "Could not open file: " << argv[1] << "\n";
        return 1;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string code = buffer.str();

    auto tokens = tokenize(code);
    auto ast = parse(tokens);
    interpret(ast);

    return 0;
}
