#include "bytecode.h"
#include "diagnostic.h"
#include "lexer.h"
#include "parser.h"
#include "pkg_manager.h"
#include "semantic.h"
#include "stdlib_modules.h"
#include "interpreter.h"

#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace dragon;

int main() {
    std::mt19937_64 rng(0xD2A60DF002ULL);
    const std::string alphabet = "abcdefghijklmnopqrstuvwxyz0123456789 \n\t\"{}[](),.:;+-*/%=<>!&|#${}\\";

    // 1. Fuzz Lexer + Parser + SemanticAnalyzer with 1,500 random/mutated inputs
    for (int iter = 0; iter < 1500; ++iter) {
        size_t len = rng() % 128;
        std::string s;
        s.reserve(len);
        for (size_t i = 0; i < len; ++i) {
            s.push_back(alphabet[rng() % alphabet.size()]);
        }
        try {
            auto tokens = tokenize(s, "<fuzz>");
            auto prog = parse(tokens, 64);
            SemanticAnalyzer sem;
            sem.analyze(prog);
        } catch (const DragonError&) {
        } catch (const ParseErrorCollection&) {
        } catch (const SemanticErrorCollection&) {
        }
    }

    // 2. Fuzz .drnc bytecode deserializer with 500 random/corrupted byte buffers
    for (int iter = 0; iter < 500; ++iter) {
        size_t len = rng() % 256;
        std::vector<uint8_t> buf(len);
        for (size_t i = 0; i < len; ++i) {
            buf[i] = static_cast<uint8_t>(rng() & 0xFF);
        }
        try {
            deserializeBytecode(buf, "<fuzz.drnc>");
        } catch (const DragonError&) {
        }
    }

    // 3. Fuzz std/json parse() with 500 mutated JSON strings
    Interpreter interp;
    SourceSpan sp{"<fuzz_json>", 1, 1, 0, 0};
    auto jsonMod = createStdlibModule(interp, "std/json", sp);
    auto parseFn = jsonMod->exports.at("parse").asCallable();
    for (int iter = 0; iter < 500; ++iter) {
        size_t len = rng() % 96;
        std::string s;
        for (size_t i = 0; i < len; ++i) {
            s.push_back(alphabet[rng() % alphabet.size()]);
        }
        try {
            parseFn->call(interp, {Value(s)}, sp);
        } catch (const DragonError&) {
        }
    }

    std::cout << "Dragon fuzz smoke suite passed (2,500 deterministic seed iterations, 0 crashes).\n";
    return 0;
}
