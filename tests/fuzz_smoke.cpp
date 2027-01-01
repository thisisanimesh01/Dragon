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
#include <sstream>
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

    // 1. Fuzz Lexer + Parser + SemanticAnalyzer with 3,000 random/mutated/UTF-8/nested inputs
    for (int iter = 0; iter < 3000; ++iter) {
        std::string s;
        if (iter % 10 == 0) {
            // Deeply nested parentheses/blocks to exercise parser depth guards
            size_t depth = 1 + (rng() % 96);
            s = std::string(depth, '(') + "1" + std::string(depth, ')');
        } else if (iter % 10 == 1) {
            // Invalid UTF-8 byte sequences
            s = "let x = \"";
            s.push_back(static_cast<char>(0xFF));
            s.push_back(static_cast<char>(0x80));
            s += "\"";
        } else {
            size_t len = rng() % 128;
            s.reserve(len);
            for (size_t i = 0; i < len; ++i) {
                s.push_back(alphabet[rng() % alphabet.size()]);
            }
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

    for (int iter = 0; iter < 2500; ++iter) {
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
    for (int iter = 0; iter < 1500; ++iter) {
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

    for (int iter = 0; iter < 1500; ++iter) {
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

    // 5. Differential Tree-Walk vs VM fuzzing on generated valid Dragon programs (2,000 iterations)
    const char* ops[] = {"+", "-", "*", "/", "%", "<", "<=", ">", ">=", "==", "!="};
    for (int iter = 0; iter < 2000; ++iter) {
        int64_t a = static_cast<int64_t>((rng() % 201)) - 100;
        int64_t b = static_cast<int64_t>((rng() % 21)) - 10;
        const char* op = ops[rng() % 11];
        std::string src =
            "def f(x, y = " + std::to_string(b) + ") {\n"
            "    try { return x " + std::string(op) + " y } catch e { return e[\"type\"] }\n"
            "}\n"
            "let xs = [1, 2, 3, 4]\n"
            "let cl = fn(z) => f(z)\n"
            "say cl(" + std::to_string(a) + ")\n"
            "say xs[" + std::to_string(rng() % 5) + ":" + std::to_string(rng() % 5) + "]\n"
            "say ((" + std::to_string(a) + " != 0) && (" + std::to_string(b) + " != 0))\n";

        auto runBoth = [&](bool useVm, bool& threw) -> std::string {
            threw = false;
            RuntimeConfig cfg;
            cfg.maxSteps = 5000;
            cfg.maxCallDepth = 32;
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                auto prog = parse(tokenize(src, "<diff_fuzz.drn>"));
                SemanticAnalyzer sem;
                sem.analyze(prog);
                if (useVm) {
                    BytecodeCompiler comp;
                    DragonVM vm(cfg);
                    vm.execute(comp.compile(prog, "<diff_fuzz.drn>"));
                } else {
                    Interpreter interp(cfg);
                    interp.execute(prog);
                }
            } catch (const DragonError&) {
                threw = true;
            }
            std::cout.rdbuf(oldBuf);
            return oss.str();
        };
        bool treeThrew = false, vmThrew = false;
        std::string treeOut = runBoth(false, treeThrew);
        std::string vmOut = runBoth(true, vmThrew);
        if (treeThrew != vmThrew || (!treeThrew && treeOut != vmOut)) {
            std::cerr << "Differential fuzz mismatch on seed iter " << iter << "\n" << src << "\n";
            return 1;
        }
    }

    // 6. Targeted -O0 vs -O1 vs Tree-Walk optimization-equivalence fuzzing (2,000 iterations)
    for (int iter = 0; iter < 2000; ++iter) {
        int64_t a = static_cast<int64_t>((rng() % 201)) - 100;
        int64_t b = static_cast<int64_t>((rng() % 21)) - 10;
        const char* op = ops[rng() % 11];
        std::string cond = (rng() % 2 == 0) ? "true" : "false";
        std::string src =
            "def f() {\n"
            "    const K = " + std::to_string(a) + "\n"
            "    if " + cond + " {\n"
            "        try { return K " + std::string(op) + " (" + std::to_string(b) + ") } catch e { return e[\"type\"] }\n"
            "    } else {\n"
            "        return (" + std::to_string(a) + " + " + std::to_string(b) + ")\n"
            "    }\n"
            "    return 99999\n"
            "}\n"
            "say f()\n"
            "say (!(!(" + std::to_string(a) + " < " + std::to_string(b) + ")))\n";

        auto runMode = [&](int mode, bool& threw) -> std::string {
            threw = false;
            RuntimeConfig cfg;
            cfg.maxSteps = 5000;
            cfg.maxCallDepth = 32;
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                auto prog = parse(tokenize(src, "<opt_fuzz.drn>"));
                SemanticAnalyzer sem;
                sem.analyze(prog);
                if (mode == 0) {
                    Interpreter interp(cfg);
                    interp.execute(prog);
                } else {
                    auto lvl = (mode == 2) ? OptimizationLevel::O1 : OptimizationLevel::O0;
                    BytecodeCompiler comp(lvl);
                    DragonVM vm(cfg);
                    vm.setOptimizationLevel(lvl);
                    vm.execute(comp.compile(prog, "<opt_fuzz.drn>"));
                }
            } catch (const DragonError&) {
                threw = true;
            }
            std::cout.rdbuf(oldBuf);
            return oss.str();
        };

        bool t0 = false, t1 = false, t2 = false;
        std::string o0 = runMode(0, t0);
        std::string o1 = runMode(1, t1);
        std::string o2 = runMode(2, t2);
        if (t0 != t1 || t0 != t2 || (!t0 && (o0 != o1 || o0 != o2))) {
            std::cerr << "Opt equivalence fuzz mismatch on iter " << iter << "\n" << src << "\n";
            return 1;
        }
    }

    // 7. Additional stress fuzzing on arithmetic/comparison/call-depth fast paths (3,000 iterations)
    for (int iter = 0; iter < 3000; ++iter) {
        int64_t a = static_cast<int64_t>((rng() % 2001)) - 1000;
        int64_t b = static_cast<int64_t>((rng() % 201)) - 100;
        const char* op = ops[rng() % 11];
        std::string src =
            "def step(x, y) {\n"
            "    let acc = 0\n"
            "    try {\n"
            "        acc = (x " + std::string(op) + " y)\n"
            "    } catch e {\n"
            "        return e[\"type\"]\n"
            "    }\n"
            "    return acc\n"
            "}\n"
            "say step(" + std::to_string(a) + ", " + std::to_string(b) + ")\n";
        auto runM = [&](bool useVm, bool& threw) -> std::string {
            threw = false;
            RuntimeConfig cfg;
            cfg.maxSteps = 5000;
            cfg.maxCallDepth = 32;
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                auto prog = parse(tokenize(src, "<m2_fuzz.drn>"));
                SemanticAnalyzer sem;
                sem.analyze(prog);
                if (useVm) {
                    BytecodeCompiler comp(OptimizationLevel::O1);
                    DragonVM vm(cfg);
                    vm.execute(comp.compile(prog, "<m2_fuzz.drn>"));
                } else {
                    Interpreter interp(cfg);
                    interp.execute(prog);
                }
            } catch (const DragonError&) {
                threw = true;
            }
            std::cout.rdbuf(oldBuf);
            return oss.str();
        };
        bool tT = false, vT = false;
        std::string tO = runM(false, tT);
        std::string vO = runM(true, vT);
        if (tT != vT || (!tT && tO != vO)) {
            std::cerr << "M2 fast-path fuzz mismatch iter " << iter << "\n" << src << "\n";
            return 1;
        }
    }

    // 8. Mixed-type & boundary 3-way differential fuzzing (5,000 iterations)
    for (int iter = 0; iter < 5000; ++iter) {
        int kind = static_cast<int>(rng() % 3);
        std::string lhs, rhs;
        if (kind == 0) {
            lhs = std::to_string(static_cast<int64_t>(rng() % 2001) - 1000);
            rhs = std::to_string(static_cast<double>(static_cast<int64_t>(rng() % 201) - 100) / 2.0);
        } else if (kind == 1) {
            lhs = std::to_string(static_cast<int64_t>(rng() % 2001) - 1000);
            rhs = std::to_string(static_cast<int64_t>(rng() % 21) - 10);
        } else {
            lhs = "\"a\"";
            rhs = "\"b\"";
        }
        const char* op = ops[rng() % 11];
        std::string src =
            "try { say ((" + lhs + ") " + std::string(op) + " (" + rhs + ")) } catch e { say e[\"type\"] }\n";
        auto run3 = [&](int mode, bool& threw) -> std::string {
            threw = false;
            RuntimeConfig cfg;
            cfg.maxSteps = 5000;
            cfg.maxCallDepth = 32;
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                auto prog = parse(tokenize(src, "<m3_fuzz.drn>"));
                SemanticAnalyzer sem;
                sem.analyze(prog);
                if (mode == 0) {
                    Interpreter interp(cfg);
                    interp.execute(prog);
                } else {
                    auto lvl = (mode == 2) ? OptimizationLevel::O1 : OptimizationLevel::O0;
                    BytecodeCompiler comp(lvl);
                    DragonVM vm(cfg);
                    vm.setOptimizationLevel(lvl);
                    vm.execute(comp.compile(prog, "<m3_fuzz.drn>"));
                }
            } catch (const DragonError&) {
                threw = true;
            }
            std::cout.rdbuf(oldBuf);
            return oss.str();
        };
        bool t0 = false, t1 = false, t2 = false;
        std::string o0 = run3(0, t0);
        std::string o1 = run3(1, t1);
        std::string o2 = run3(2, t2);
        if (t0 != t1 || t0 != t2 || (!t0 && (o0 != o1 || o0 != o2))) {
            std::cerr << "M3 mixed-type fuzz mismatch iter " << iter << "\n" << src << "\n";
            return 1;
        }
    }

    std::cout << "Dragon fuzz smoke suite passed (20,500 deterministic seed iterations, 0 crashes).\n";
    return 0;
}
