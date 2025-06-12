#include <iostream>
#include <fstream>
#include <sstream>
#include <string>

#include "lexer.h"
#include "parser.h"
#include "interpreter.h"

int main(int argc, char* argv[]) {               // Main function to run the Dragon interpreter
    if (argc < 2) {
        std::cerr << "Usage: dragon <file.drn>\n";       // Check if the user has provided a file to run
        return 1;
    }

    std::ifstream file(argv[1]);                  // Open the file specified by the user
    if (!file.is_open()) {
        std::cerr << "Could not open file: " << argv[1] << "\n";          // If the file cannot be opened, print an error message and exit
        return 1;  
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string code = buffer.str();

    try {                                       // Try to tokenize, parse, and interpret the code
        auto tokens = tokenize(code);
        auto ast = parse(tokens);
        interpret(ast);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";        // If any error occurs during tokenization, parsing, or interpretation, catch the exception and print the error message
        return 1;
    }

    return 0;
}