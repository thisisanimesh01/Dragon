#include "bytecode.h"
#include "compiler.h"
#include "diagnostic.h"
#include "interpreter.h"
#include "lexer.h"
#include "parser.h"
#include "pkg_manager.h"
#include "semantic.h"
#include "stdlib_modules.h"
#include "vm.h"

#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace dragon;

namespace {

uint64_t fnv1a64(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

void recomputeDrncChecksum(std::vector<uint8_t>& buf) {
    if (buf.size() < 8) return;
    uint64_t h = fnv1a64(buf.data(), buf.size() - 8);
    for (int i = 0; i < 8; ++i) {
        buf[buf.size() - 8 + i] = static_cast<uint8_t>((h >> (i * 8)) & 0xFF);
    }
}

} // namespace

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

    // 2. Structure-aware .drnc bytecode fuzzing using valid compiled seed + valid checksums
    auto seedProg = parse(tokenize(
        "def add(a, b) { return a + b }\n"
        "let x = add(2, 3)\n"
        "if x > 0 { x += 1 }\n",
        "<seed.drn>"));
    BytecodeCompiler compiler;
    BytecodeModule seedMod = compiler.compile(seedProg, "<seed.drn>");
    std::vector<uint8_t> seedBytes = serializeBytecode(seedMod);

    for (int iter = 0; iter < 1000; ++iter) {
        std::vector<uint8_t> mutated = seedBytes;
        if (mutated.size() > 16) {
            int mutations = 1 + static_cast<int>(rng() % 4);
            for (int m = 0; m < mutations; ++m) {
                size_t idx = 6 + (rng() % (mutated.size() - 14));
                mutated[idx] = static_cast<uint8_t>(rng() & 0xFF);
            }
            if (iter % 3 == 0 && mutated.size() > 20) {
                mutated.resize(mutated.size() - (1 + (rng() % 10)));
            }
            recomputeDrncChecksum(mutated);
        }
        try {
            BytecodeModule m = deserializeBytecode(mutated, "<fuzz.drnc>");
            RuntimeConfig cfg;
            cfg.maxSteps = 5000;
            cfg.maxCallDepth = 32;
            DragonVM vm(cfg);
            vm.execute(m);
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

    // 4. Structure-aware .drnc fuzzing on closures, default args, and exception handlers (500 iterations)
    auto modSeedProg = parse(tokenize(
        "def f(a = 1, b = 2) { return fn(c = 3) => a + b + c }\n"
        "try { say f()(4) } catch e { say e }\n",
        "<mod_seed.drn>"));
    BytecodeModule modSeed = compiler.compile(modSeedProg, "<mod_seed.drn>");
    std::vector<uint8_t> modSeedBytes = serializeBytecode(modSeed);

    for (int iter = 0; iter < 500; ++iter) {
        std::vector<uint8_t> mutated = modSeedBytes;
        if (mutated.size() > 16) {
            int mutations = 1 + static_cast<int>(rng() % 4);
            for (int m = 0; m < mutations; ++m) {
                size_t idx = 6 + (rng() % (mutated.size() - 14));
                mutated[idx] = static_cast<uint8_t>(rng() & 0xFF);
            }
            recomputeDrncChecksum(mutated);
        }
        try {
            BytecodeModule m = deserializeBytecode(mutated, "<fuzz_mod.drnc>");
            RuntimeConfig cfg;
            cfg.maxSteps = 5000;
            cfg.maxCallDepth = 32;
            DragonVM vm(cfg);
            vm.execute(m);
        } catch (const DragonError&) {
        }
    }

    std::cout << "Dragon fuzz smoke suite passed (3,500 deterministic seed iterations, 0 crashes).\n";
    return 0;
}
