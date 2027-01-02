#include "bytecode.h"
#include "compiler.h"
#include "diagnostic.h"
#include "interpreter.h"
#include "lexer.h"
#include "lsp.h"
#include "lsp_analysis.h"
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

    // 25,000 targeted Phase 5 M1-M4 data/net/http/fs/system/process/concurrency fuzz & 3-way differential iterations
    for (int iter = 0; iter < 25000; ++iter) {
        uint32_t seed = 0x5A5E0001u + static_cast<uint32_t>(iter);
        std::mt19937 rng5(seed);
        int kind = static_cast<int>(rng5() % 10);
        std::string src;
        if (kind == 0) {
            // std/bytes & std/encoding round-trip / malformed decode
            int b0 = static_cast<int>(rng5() % 256);
            int b1 = static_cast<int>(rng5() % 256);
            int b2 = static_cast<int>(rng5() % 256);
            if (iter % 4 == 0) {
                src = "import \"std/encoding\" as e\nsay e.hex_decode(\"" +
                      std::string(1, static_cast<char>('g' + (rng5() % 10))) + "0\")\n";
            } else {
                src = "import \"std/bytes\" as b\nimport \"std/encoding\" as e\n"
                      "let d = b.from_list([" + std::to_string(b0) + "," + std::to_string(b1) + "," + std::to_string(b2) + "])\n"
                      "say b.equals(d, e.base64_decode(e.base64_encode(d)))\n"
                      "say b.equals(d, e.hex_decode(e.hex_encode(d)))\n";
            }
        } else if (kind == 1) {
            // std/csv round-trip or malformed quote
            if (iter % 5 == 0) {
                src = "import \"std/csv\" as c\nsay c.parse(\"\\\"abc\")\n";
            } else {
                std::string f1 = (rng5() % 2 == 0) ? "a,b" : "plain";
                std::string f2 = std::to_string(rng5() % 1000);
                src = "import \"std/csv\" as c\n"
                      "let s = c.stringify([[\"" + f1 + "\", \"" + f2 + "\"]])\n"
                      "let r = c.parse(s)\n"
                      "say r[0][0]\nsay r[0][1]\n";
            }
        } else if (kind == 2) {
            // std/regex bounded NFA patterns (including zero-length & replacement)
            static const char* kPats[] = {"^a+b$", "\\d+", "(ab|cd)+", "[a-z]+", "[bad", "", "a*"};
            static const char* kInputs[] = {"aaab", "x123y", "abcdab", "hello", "a"};
            const char* p = kPats[rng5() % 7];
            const char* inp = kInputs[rng5() % 5];
            if (iter % 3 == 0) {
                src = std::string("import \"std/regex\" as r\nsay r.replace(\"") + p + "\", \"" + inp + "\", \"X\")\n";
            } else {
                src = std::string("import \"std/regex\" as r\nsay r.is_match(\"") + p + "\", \"" + inp + "\")\n";
            }
        } else if (kind == 3) {
            // std/statistics
            int a = static_cast<int>(rng5() % 100);
            int b = static_cast<int>(rng5() % 100);
            int c = static_cast<int>(rng5() % 100);
            src = "import \"std/statistics\" as st\n"
                  "let xs = [" + std::to_string(a) + "," + std::to_string(b) + "," + std::to_string(c) + "]\n"
                  "say st.count(xs)\nsay st.sum(xs)\nsay st.median(xs)\n";
        } else if (kind == 4) {
            // std/collections & std/strings
            int x = static_cast<int>(rng5() % 5);
            int y = static_cast<int>(rng5() % 5);
            src = "import \"std/collections\" as col\nimport \"std/strings\" as s\n"
                  "say col.unique([" + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(x) + "])\n"
                  "say s.pad_left(\"" + std::to_string(x) + "\", 3, \"0\")\n";
        } else if (kind == 5) {
            // std/path & std/system safe queries
            src = "import \"std/path\" as p\nimport \"std/system\" as sys\n"
                  "say p.normalize(\"a/b/../c/" + std::to_string(rng5() % 10) + "\")\n"
                  "say p.stem(\"file_" + std::to_string(rng5() % 10) + ".tar.gz\")\n"
                  "say len(sys.os()) > 0\nsay sys.cpu_count() >= 1\n";
        } else if (kind == 6) {
            // std/http URL/header validation & deny-by-default parity
            static const char* kUrls[] = {"file:///etc/passwd", "ftp://example.com", "http://127.0.0.1:80/", "http://bad host/"};
            src = std::string("import \"std/http\" as h\nsay h.get(\"") + kUrls[rng5() % 4] + "\")\n";
        } else if (kind == 7) {
            // std/net & std/process deny-by-default parity
            if (iter % 2 == 0) {
                src = "import \"std/net\" as n\nsay n.connect(\"127.0.0.1\", " + std::to_string(rng5() % 70000) + ")\n";
            } else {
                src = "import \"std/process\" as pr\nsay pr.run(\"/bin/echo\", [\"x\"])\n";
            }
        } else if (kind == 8) {
            // std/task bounded spawn/await/status/cancel parity
            int a = static_cast<int>(10 + (rng5() % 50));
            int b = static_cast<int>(5 + (rng5() % 20));
            if (iter % 10 == 0) {
                src = "import \"std/task\" as t\n"
                      "let id = t.spawn(\"std/math::gcd\", [" + std::to_string(a) + "," + std::to_string(b) + "])\n"
                      "say t.await(id, 5000)\nsay t.status(id)\n";
            } else {
                src = "import \"std/task\" as t\nsay t.status(9999)\n";
            }
        } else {
            // std/channel bounded send/receive/try_receive/close parity
            int cap = static_cast<int>(1 + (rng5() % 4));
            int val = static_cast<int>(rng5() % 100);
            src = "import \"std/channel\" as ch\n"
                  "let c = ch.create(" + std::to_string(cap) + ")\n"
                  "say ch.try_send(c, " + std::to_string(val) + ")\n"
                  "say ch.try_receive(c)[\"value\"]\n"
                  "ch.close(c)\nsay ch.is_closed(c)\n";
        }

        auto run3 = [&](int mode, bool& threw) -> std::string {
            threw = false;
            RuntimeConfig cfg;
            cfg.maxSteps = 5000;
            cfg.maxCallDepth = 32;
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                auto prog = parse(tokenize(src, "<p5_fuzz.drn>"));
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
                    vm.execute(comp.compile(prog, "<p5_fuzz.drn>"));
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
            std::cerr << "Phase 5 M1 fuzz mismatch iter " << iter << "\n" << src << "\n";
            return 1;
        }
    }

    // 6. Phase 6 M1 LSP protocol, JSON-RPC, Unicode, and incomplete-source fuzzing (5,000 iterations)
    std::mt19937_64 rng6(0x6D316C7370ULL);
    for (int iter = 0; iter < 5000; ++iter) {
        int mode = iter % 4;
        if (mode == 0) {
            // Malformed LSP framing + partial EOF fuzzing
            static const char* kHeaders[] = {
                "Content-Length: abc\r\n\r\n{}",
                "Content-Length: 999999999\r\n\r\n",
                "X-Bad-Header\r\n\r\n",
                "Content-Length: 10\r\n\r\n{",
                "Content-Length: 2\r\n\r\n{}"
            };
            std::istringstream in(kHeaders[rng6() % 5]);
            std::ostringstream out;
            DragonLspServer srv;
            srv.run(in, out);
        } else if (mode == 1) {
            // Random / malformed JSON-RPC payloads
            std::string body;
            size_t len = 1 + (rng6() % 64);
            for (size_t k = 0; k < len; ++k) {
                body.push_back(static_cast<char>(32 + (rng6() % 95)));
            }
            DragonLspServer srv;
            std::ostringstream out;
            srv.handleMessage(body, out);
        } else if (mode == 2) {
            // Unicode / UTF-16 / CRLF round-trip & position conversion fuzzing
            std::string line = "let s = \"";
            static const char* kChars[] = {"a", "é", "中", "😀", "🚀"};
            for (int k = 0; k < 6; ++k) line += kChars[rng6() % 5];
            line += "\"\r\nlet x = 1\r\n";
            lsp::LineIndex idx;
            idx.build(line);
            size_t off = rng6() % (line.size() + 1);
            auto pos = idx.offsetToPos(off, lsp::PositionEncoding::Utf16);
            size_t back = idx.posToOffset(pos, lsp::PositionEncoding::Utf16);
            if (back > line.size()) {
                std::cerr << "Phase 6 M1 fuzz position out of bounds iter " << iter << "\n";
                return 1;
            }
        } else {
            // Incomplete / malformed Dragon source static analysis + LSP queries
            static const char* kSnippets[] = {
                "import \"std/",
                "import \"std/math\" as m\nm.",
                "def foo(a, b) {\n  let x = a +\n",
                "struct P { x, y }\nlet p = P(1, 2)\np.",
                "let a = \"😀\"\nlet b = a + "
            };
            std::string src = kSnippets[rng6() % 5];
            if (iter % 8 == 0) src.push_back(static_cast<char>('a' + (rng6() % 26)));
            lsp::WorkspaceIndex ws;
            auto enc = (iter % 2 == 0) ? lsp::PositionEncoding::Utf16 : lsp::PositionEncoding::Utf8;
            ws.openDocument("file:///fuzz.drn", src, iter + 1, enc);
            lsp::LspPosition pos{0, rng6() % 20};
            (void)ws.complete("file:///fuzz.drn", pos, enc, true);
            (void)ws.hover("file:///fuzz.drn", pos, enc);
            (void)ws.signatureHelp("file:///fuzz.drn", pos, enc);
            (void)ws.definition("file:///fuzz.drn", pos, enc);
            (void)ws.semanticTokens("file:///fuzz.drn", enc);
            (void)ws.prepareRename("file:///fuzz.drn", pos, enc);
        }
    }

    std::cout << "Dragon fuzz smoke suite passed (50,500 deterministic seed iterations, 0 crashes).\n";
    return 0;
}
