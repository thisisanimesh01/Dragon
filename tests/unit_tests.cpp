#include "ast.h"
#include "bytecode.h"
#include "compiler.h"
#include "devtools.h"
#include "diagnostic.h"
#include "interpreter.h"
#include "lexer.h"
#include "lsp.h"
#include "parser.h"
#include "pkg_manager.h"
#include "semantic.h"
#include "vm.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif

using namespace dragon;

namespace {

int gPassed = 0;
int gFailed = 0;

struct StdoutCapture {
    std::ostringstream oss;
    std::streambuf* old = nullptr;
    StdoutCapture() { old = std::cout.rdbuf(oss.rdbuf()); }
    ~StdoutCapture() { std::cout.rdbuf(old); }
    std::string str() const { return oss.str(); }
};

std::string runCode(const std::string& code, RuntimeConfig cfg = {}) {
    StdoutCapture cap;
    auto tokens = tokenize(code, "<test>");
    auto prog = parse(tokens);
    SemanticAnalyzer sem;
    sem.analyze(prog);
    Interpreter interp(cfg);
    interp.execute(prog);
    return cap.str();
}

std::string runVmCode(const std::string& code, RuntimeConfig cfg = {}) {
    StdoutCapture cap;
    auto tokens = tokenize(code, "<test>");
    auto prog = parse(tokens);
    SemanticAnalyzer sem;
    sem.analyze(prog);
    BytecodeCompiler compiler;
    auto mod = compiler.compile(prog, "<test>");
    DragonVM vm(cfg);
    vm.execute(mod);
    return cap.str();
}

#define TEST_CASE(name) \
    void test_##name(); \
    struct Reg_##name { \
        Reg_##name() { \
            try { \
                test_##name(); \
                gPassed++; \
            } catch (const std::exception& e) { \
                gFailed++; \
                std::cerr << "[FAIL] " << #name << ": " << e.what() << "\n"; \
            } \
        } \
    } reg_##name; \
    void test_##name()

void require(bool cond, const std::string& msg) {
    if (!cond) throw std::runtime_error(msg);
}

template <typename ErrT, typename Fn>
void requireThrows(Fn fn, const std::string& msg) {
    bool threw = false;
    try {
        fn();
    } catch (const ErrT&) {
        threw = true;
    }
    if (!threw) throw std::runtime_error("Expected exception: " + msg);
}

// -------------------- A. LEXER TESTS --------------------

TEST_CASE(lexer_valid_tokens_and_spans) {
    auto tokens = tokenize("let _x1 = 42 + 3.14 // comment\nsay \"hi\\n\"", "t.drn");
    require(tokens[0].type == TokenType::KW_LET, "expected KW_LET");
    require(tokens[0].span.line == 1 && tokens[0].span.column == 1, "expected 1:1");
    require(tokens[1].type == TokenType::IDENTIFIER && tokens[1].lexeme == "_x1", "expected _x1");
    require(tokens[2].type == TokenType::EQUAL, "expected =");
    require(tokens[3].type == TokenType::INT_LITERAL && tokens[3].lexeme == "42", "expected 42");
    require(tokens[4].type == TokenType::PLUS, "expected +");
    require(tokens[5].type == TokenType::FLOAT_LITERAL && tokens[5].lexeme == "3.14", "expected 3.14");
    require(tokens[6].type == TokenType::NEWLINE, "expected newline");
    require(tokens[7].type == TokenType::KW_SAY, "expected say");
    require(tokens[8].type == TokenType::STRING_LITERAL && tokens[8].lexeme == "hi\n", "expected escaped string");
    require(tokens.back().type == TokenType::END_OF_FILE, "expected EOF");
}

TEST_CASE(lexer_rejects_malformed_inputs) {
    requireThrows<DragonError>([]() { tokenize("let x = @"); }, "unrecognized char @");
    requireThrows<DragonError>([]() { tokenize("let x = \"unterminated"); }, "unterminated string");
    requireThrows<DragonError>([]() { tokenize("let x = \"bad\\q\""); }, "invalid escape");
    requireThrows<DragonError>([]() { tokenize("let x = 12."); }, "trailing dot");
    requireThrows<DragonError>([]() { tokenize("let x = 12abc"); }, "number with ident suffix");
    requireThrows<DragonError>([]() { tokenize("let x = 1 & 2"); }, "single &");
    requireThrows<DragonError>([]() { tokenize("let x = 1 | 2"); }, "single |");
}

// -------------------- B. PARSER TESTS --------------------

TEST_CASE(parser_precedence_and_associativity) {
    std::string out = runCode(
        "say 2 + 3 * 4\n"
        "say (2 + 3) * 4\n"
        "say 10 - 3 - 2\n"
        "say -5 + 3\n"
        "say 10 % 3\n"
    );
    require(out == "14\n20\n5\n-2\n1\n", "unexpected precedence output: " + out);
}

TEST_CASE(parser_malformed_and_progress_guarantee) {
    requireThrows<ParseErrorCollection>([]() { parse(tokenize("let = 5")); }, "missing var name");
    requireThrows<ParseErrorCollection>([]() { parse(tokenize("let x = ")); }, "missing expr");
    requireThrows<ParseErrorCollection>([]() { parse(tokenize("say (1 + 2")); }, "missing )");
    requireThrows<ParseErrorCollection>([]() { parse(tokenize("def f(a, ) { return 1 }")); }, "trailing comma in params");
    requireThrows<ParseErrorCollection>([]() { parse(tokenize("if true { say 1")); }, "missing }");
    // Regression: unknown tokens / incomplete statements must not hang
    requireThrows<ParseErrorCollection>([]() { parse(tokenize("1 + * 2\nlet x =")); }, "error recovery terminates");
}

TEST_CASE(parser_nesting_limit) {
    std::string deep(300, '(');
    deep += "1";
    deep += std::string(300, ')');
    auto tokens = tokenize(deep);
    requireThrows<ParseErrorCollection>([&]() { parse(tokens, 64); }, "nesting depth limit");
}

// -------------------- C. RUNTIME, TYPES, SCOPES --------------------

TEST_CASE(runtime_types_and_empty_string) {
    std::string out = runCode(
        "let s = \"\"\n"
        "say len(s)\n"
        "say type(s)\n"
        "say type(42)\n"
        "say type(3.5)\n"
        "say type(true)\n"
        "say type(null)\n"
        "say 10 == 10.0\n"
        "say 10 == \"10\"\n"
    );
    require(out == "0\nstring\nint\nfloat\nbool\nnull\ntrue\nfalse\n", "unexpected type output: " + out);
}

TEST_CASE(runtime_short_circuit_and_logic) {
    std::string out = runCode(
        "say false && (1 / 0 > 0)\n"
        "say true || (1 / 0 > 0)\n"
        "say !false\n"
    );
    require(out == "false\ntrue\ntrue\n", "short-circuit failed: " + out);
}

TEST_CASE(runtime_lexical_scoping_and_shadowing) {
    std::string out = runCode(
        "let x = 10\n"
        "{\n"
        "    let x = 20\n"
        "    say x\n"
        "}\n"
        "say x\n"
    );
    require(out == "20\n10\n", "scoping failed: " + out);
}

TEST_CASE(runtime_arithmetic_safety) {
    requireThrows<DragonError>([]() { runCode("say 1 / 0"); }, "div by zero");
    requireThrows<DragonError>([]() { runCode("say 1 % 0"); }, "mod by zero");
    requireThrows<DragonError>([]() { runCode("say 9223372036854775807 + 1"); }, "int64 add overflow");
    requireThrows<DragonError>([]() { runCode("say -9223372036854775807 - 2"); }, "int64 sub overflow");
}

// -------------------- D. CONTROL FLOW & FUNCTIONS --------------------

TEST_CASE(control_flow_if_while_for_break_continue) {
    std::string out = runCode(
        "let x = 10\n"
        "let y = 20\n"
        "if x > y { say \"gt\" } else if x == y { say \"eq\" } else { say \"lt\" }\n"
        "let i = 0\n"
        "while i < 5 {\n"
        "    i = i + 1\n"
        "    if i == 2 { continue }\n"
        "    if i == 4 { break }\n"
        "    say i\n"
        "}\n"
        "let sum = 0\n"
        "for n in [1, 2, 3, 4] {\n"
        "    sum = sum + n\n"
        "}\n"
        "say sum\n"
    );
    require(out == "lt\n1\n3\n10\n", "control flow failed: " + out);
}

TEST_CASE(functions_recursion_and_closures) {
    std::string out = runCode(
        "def factorial(n) {\n"
        "    if n <= 1 { return 1 }\n"
        "    return n * factorial(n - 1)\n"
        "}\n"
        "say factorial(5)\n"
        "def makeCounter(start) {\n"
        "    let count = start\n"
        "    def inc() {\n"
        "        count = count + 1\n"
        "        return count\n"
        "    }\n"
        "    return inc\n"
        "}\n"
        "let c = makeCounter(10)\n"
        "say c()\n"
        "say c()\n"
    );
    require(out == "120\n11\n12\n", "functions/closures failed: " + out);
}

TEST_CASE(functions_errors_and_recursion_limit) {
    requireThrows<DragonError>([]() {
        runCode("def f(a) { return a }\nsay f(1, 2)");
    }, "arity mismatch");
    requireThrows<DragonError>([]() {
        runCode("let x = 5\nx()");
    }, "non-callable");
    requireThrows<DragonError>([]() {
        RuntimeConfig cfg;
        cfg.maxCallDepth = 20;
        runCode("def inf(n) { return inf(n + 1) }\ninf(0)", cfg);
    }, "recursion depth limit");
    requireThrows<DragonError>([]() {
        RuntimeConfig cfg;
        cfg.maxSteps = 100;
        runCode("while true { let a = 1 }", cfg);
    }, "step budget limit");
}

// -------------------- E. LISTS, STDLIB, SEMANTICS --------------------

TEST_CASE(lists_and_stdlib) {
    std::string out = runCode(
        "let nums = [10, 20, 30]\n"
        "say nums[1]\n"
        "say len(nums)\n"
        "push(nums, 40)\n"
        "nums[0] = 5\n"
        "say nums\n"
        "say pop(nums)\n"
        "say min(nums)\n"
        "say max(nums)\n"
        "say abs(-7)\n"
        "say int(\"42\") + 8\n"
        "say join(split(\"a,b,c\", \",\"), \"-\")\n"
    );
    require(out == "20\n3\n[5, 20, 30, 40]\n40\n5\n30\n7\n50\na-b-c\n", "stdlib failed: " + out);
    requireThrows<DragonError>([]() { runCode("let a = [1, 2]\nsay a[5]"); }, "index out of bounds");
    requireThrows<DragonError>([]() { runCode("let a = [1, 2]\nsay a[-1]"); }, "negative index");
}

TEST_CASE(semantic_validation_errors) {
    requireThrows<SemanticErrorCollection>([]() { runCode("return 1"); }, "return outside fn");
    requireThrows<SemanticErrorCollection>([]() { runCode("break"); }, "break outside loop");
    requireThrows<SemanticErrorCollection>([]() { runCode("continue"); }, "continue outside loop");
    requireThrows<SemanticErrorCollection>([]() { runCode("5 = 10"); }, "invalid assign target");
    requireThrows<SemanticErrorCollection>([]() { runCode("def f(a, a) { return a }"); }, "dup param");
}

// -------------------- F. DIAGNOSTICS & AST DUMP --------------------

TEST_CASE(diagnostics_and_ast_dump) {
    auto tokens = tokenize("let x = 1 + 2", "demo.drn");
    auto prog = parse(tokens);
    std::string astStr = dumpAst(prog);
    require(astStr.find("LetStmt(x)") != std::string::npos, "AST dump missing LetStmt");
    require(astStr.find("Binary(+)") != std::string::npos, "AST dump missing Binary(+)");

    DragonError err(ErrorCategory::Runtime, SourceSpan{"demo.drn", 1, 9, 8, 9}, "division by zero");
    std::string diag = formatDiagnostic(err, "let x = 1 / 0");
    require(diag.find("demo.drn:1:9: runtime error: division by zero") != std::string::npos, "diag format");
    require(diag.find("^") != std::string::npos, "diag caret");
}

// -------------------- G. REMEDIATION REGRESSION TESTS --------------------

TEST_CASE(regression_floor_ceil_exact_int_and_bounds) {
    std::string out = runCode(
        "say floor(9223372036854775807)\n"
        "say ceil(9223372036854775807)\n"
        "say floor(9007199254740993)\n"
        "say ceil(9007199254740993)\n"
        "say floor(-3.2)\n"
        "say ceil(-3.2)\n"
    );
    require(out == "9223372036854775807\n9223372036854775807\n9007199254740993\n9007199254740993\n-4\n-3\n",
            "floor/ceil exact int failed: " + out);

    requireThrows<DragonError>([]() { runCode("say floor(1.0e30)"); }, "floor out-of-range float");
    requireThrows<DragonError>([]() { runCode("say ceil(-1.0e30)"); }, "ceil out-of-range float");
    requireThrows<DragonError>([]() { runCode("say floor(pow(10.0, 400.0))"); }, "floor inf");
    requireThrows<DragonError>([]() { runCode("say ceil(sqrt(0.0) / 0.0)"); }, "div zero");
}

TEST_CASE(regression_cyclic_lists_rejected) {
    requireThrows<DragonError>([]() {
        runCode("let a = [1]\npush(a, a)");
    }, "direct push cycle");
    requireThrows<DragonError>([]() {
        runCode("let a = [1]\nlet b = [a]\npush(a, b)");
    }, "indirect push cycle");
    requireThrows<DragonError>([]() {
        runCode("let a = [1]\na[0] = a");
    }, "direct index assign cycle");
    requireThrows<DragonError>([]() {
        runCode("let a = [1]\nlet b = [a]\na[0] = b");
    }, "indirect index assign cycle");
}

TEST_CASE(regression_deep_chains_bounded_by_parser_depth) {
    std::string assignChain = "let x = 0\n";
    for (int i = 0; i < 300; ++i) assignChain += "x = ";
    assignChain += "1";
    requireThrows<ParseErrorCollection>([&]() {
        parse(tokenize(assignChain), 256);
    }, "deep assignment chain");

    std::string binChain = "say 1";
    for (int i = 0; i < 300; ++i) binChain += " + 1";
    requireThrows<ParseErrorCollection>([&]() {
        parse(tokenize(binChain), 256);
    }, "deep binary chain");

    std::string ifChain = "if false { say 0 }";
    for (int i = 0; i < 300; ++i) ifChain += " else if false { say 0 }";
    requireThrows<ParseErrorCollection>([&]() {
        parse(tokenize(ifChain), 256);
    }, "deep else-if chain");

    std::string idxChain = "let a = [0]\nsay a";
    for (int i = 0; i < 300; ++i) idxChain += "[0]";
    requireThrows<ParseErrorCollection>([&]() {
        parse(tokenize(idxChain), 256);
    }, "deep postfix index chain");
}

TEST_CASE(regression_env_pruning_and_closure_cycle_collection) {
    std::string out = runCode(
        "def makeDead() {\n"
        "    let x = 42\n"
        "    def inner() { return inner }\n"
        "    return x\n"
        "}\n"
        "let i = 0\n"
        "let sum = 0\n"
        "while i < 3000 {\n"
        "    sum = sum + makeDead()\n"
        "    i = i + 1\n"
        "}\n"
        "say sum\n"
    );
    require(out == "126000\n", "env pruning / cycle collection failed: " + out);
}

TEST_CASE(regression_large_int64_min_max_equality_and_range) {
    std::string out = runCode(
        "say min(9007199254740993, 9007199254740992)\n"
        "say max(9007199254740993, 9007199254740992)\n"
        "say min([9223372036854775807, 9223372036854775806])\n"
        "say max([9223372036854775807, 9223372036854775806])\n"
        "say 9007199254740993 == 9007199254740992.0\n"
        "say len(range(9223372036854775805, 9223372036854775807, 10))\n"
    );
    require(out == "9007199254740992\n9007199254740993\n9223372036854775806\n9223372036854775807\nfalse\n1\n",
            "large int64 comparison/range failed: " + out);
}

TEST_CASE(regression_dragon11_mixed_ordering_deep_list_dag_utf8) {
    std::string out = runCode(
        "say 9007199254740993 > 9007199254740992.0\n"
        "say 9007199254740993 < 9007199254740992.0\n"
        "say 9007199254740993 <= 9007199254740992.0\n"
        "say 9007199254740993 >= 9007199254740992.0\n"
        "let a = [1]\n"
        "let b = [1]\n"
        "let i = 0\n"
        "while i < 30 {\n"
        "    a = [a, a]\n"
        "    b = [b, b]\n"
        "    i = i + 1\n"
        "}\n"
        "say a == b\n"
        "let d = [1]\n"
        "let j = 0\n"
        "while j < 1500 {\n"
        "    d = [d]\n"
        "    j = j + 1\n"
        "}\n"
        "say len(str(d)) > 1000\n"
    );
    require(out == "true\nfalse\nfalse\ntrue\ntrue\ntrue\n", "DRAGON-11 hardening failed: " + out);

    // Invalid UTF-8 rejected by lexer
    requireThrows<DragonError>([]() {
        tokenize(std::string("let x = \"\xFF\xFE\""), "bad_utf8.drn");
    }, "invalid UTF-8");
    requireThrows<DragonError>([]() {
        tokenize(std::string("let x = \"\xC0\xAF\""), "overlong_utf8.drn");
    }, "overlong UTF-8");
}

// -------------------- H. DRAGON-13 ADVANCED FEATURES --------------------

TEST_CASE(dragon13_const_and_compound_assignments) {
    std::string out = runCode(
        "const PI = 3\n"
        "let x = 10\n"
        "x += 5\n"
        "x -= 3\n"
        "x *= 2\n"
        "x /= 4\n"
        "x %= 4\n"
        "let arr = [10, 20]\n"
        "arr[1] += 5\n"
        "say PI\n"
        "say x\n"
        "say arr[1]\n"
    );
    require(out == "3\n2\n25\n", "const/compound failed: " + out);

    requireThrows<DragonError>([]() {
        runCode("const C = 10\nC = 20");
    }, "reassign const");
    requireThrows<DragonError>([]() {
        runCode("const C = 10\nC += 1");
    }, "compound assign const");
}

TEST_CASE(dragon13_maps_membership_and_slicing) {
    std::string out = runCode(
        "let m = {\"a\": 1, \"b\": 2}\n"
        "m[\"c\"] = 3\n"
        "m[\"a\"] += 10\n"
        "say m[\"a\"]\n"
        "say len(m)\n"
        "say \"b\" in m\n"
        "say has(m, \"c\")\n"
        "say del(m, \"b\")\n"
        "say \"b\" in m\n"
        "let xs = [10, 20, 30, 40, 50]\n"
        "say 30 in xs\n"
        "say \"ell\" in \"hello\"\n"
        "say xs[1:4]\n"
        "say xs[:2]\n"
        "say xs[3:]\n"
        "say \"dragon\"[1:4]\n"
    );
    require(out == "11\n3\ntrue\ntrue\ntrue\nfalse\ntrue\ntrue\n[20, 30, 40]\n[10, 20]\n[40, 50]\nrag\n",
            "maps/membership/slicing failed: " + out);
}

TEST_CASE(dragon13_lambdas_defaults_and_variadics) {
    std::string out = runCode(
        "let doubleIt = fn(x) => x * 2\n"
        "say doubleIt(7)\n"
        "let add = fn(a, b = 10) { return a + b }\n"
        "say add(5)\n"
        "say add(5, 3)\n"
        "def sumAll(first, ...rest) {\n"
        "    let total = first\n"
        "    for r in rest { total += r }\n"
        "    return total\n"
        "}\n"
        "say sumAll(1)\n"
        "say sumAll(1, 2, 3, 4)\n"
    );
    require(out == "14\n15\n8\n1\n10\n", "lambdas/defaults/variadics failed: " + out);
}

TEST_CASE(dragon13_try_catch_finally_throw) {
    std::string out = runCode(
        "let log = []\n"
        "try {\n"
        "    push(log, \"try\")\n"
        "    throw \"boom\"\n"
        "} catch e {\n"
        "    push(log, \"catch:\" + e)\n"
        "} finally {\n"
        "    push(log, \"finally\")\n"
        "}\n"
        "try {\n"
        "    let x = 1 / 0\n"
        "} catch err {\n"
        "    push(log, err[\"type\"] + \":\" + err[\"message\"])\n"
        "}\n"
        "say log\n"
    );
    require(out == "[\"try\", \"catch:boom\", \"finally\", \"runtime:Division by zero\"]\n",
            "try/catch/finally failed: " + out);
    requireThrows<DragonError>([]() { runCode("throw \"uncaught\""); }, "uncaught throw");
}

TEST_CASE(dragon13_structs_methods_interpolation_unicode) {
    std::string out = runCode(
        "struct Point {\n"
        "    x, y\n"
        "    def move(dx, dy) {\n"
        "        this.x += dx\n"
        "        this.y += dy\n"
        "    }\n"
        "    def normSq() {\n"
        "        return this.x * this.x + this.y * this.y\n"
        "    }\n"
        "}\n"
        "let p = Point(3, 4)\n"
        "p.move(1, 2)\n"
        "say \"Point(${p.x}, ${p.y}) normSq=${p.normSq()}\"\n"
        "let u = \"Hi 🐉!\"\n"
        "say utf8_len(u)\n"
        "say utf8_at(u, 3)\n"
        "say utf8_slice(u, 3, 5)\n"
    );
    require(out == "Point(4, 6) normSq=52\n5\n🐉\n🐉!\n",
            "structs/interp/unicode failed: " + out);
}

// -------------------- I. DRAGON-14 & DRAGON-18 MODULES & STDLIB --------------------

TEST_CASE(dragon14_18_stdlib_modules) {
    std::string out = runCode(
        "import \"std/math\" as m\n"
        "import \"std/strings\" as s\n"
        "import \"std/collections\" as c\n"
        "import \"std/json\" as json\n"
        "import \"std/path\" as p\n"
        "import \"std/random\" as rng\n"
        "import \"std/testing\" as t\n"
        "t.assert_eq(m.round(3.6), 4)\n"
        "t.assert_true(s.starts_with(\"dragon\", \"dra\"))\n"
        "say s.replace(\"foo bar foo\", \"foo\", \"baz\")\n"
        "let sq = c.map([1, 2, 3], fn(x) => x * x)\n"
        "say c.reduce(sq, fn(a, b) => a + b, 0)\n"
        "let obj = json.parse(\"{\\\"k\\\": [1, true, \\\"hi\\\"]}\")\n"
        "say obj[\"k\"][2]\n"
        "say json.stringify({\"a\": 1})\n"
        "say p.basename(\"/tmp/demo/app.drn\")\n"
        "rng.seed(42)\n"
        "let r1 = rng.rand_int(1, 100)\n"
        "rng.seed(42)\n"
        "t.assert_eq(rng.rand_int(1, 100), r1)\n"
    );
    require(out == "baz bar baz\n14\nhi\n{\"a\":1}\napp.drn\n", "stdlib modules failed: " + out);
}

TEST_CASE(dragon14_local_modules_cycles_and_sandbox) {
    namespace fs = std::filesystem;
    fs::path tmpDir = fs::temp_directory_path() / "dragon_mod_test";
    fs::create_directories(tmpDir);

    {
        std::ofstream f1(tmpDir / "math_ext.drn");
        f1 << "export const FACTOR = 10\n"
              "export def scale(x) { return x * FACTOR }\n";
        std::ofstream f2(tmpDir / "cyc_a.drn");
        f2 << "import \"./cyc_b.drn\"\n";
        std::ofstream f3(tmpDir / "cyc_b.drn");
        f3 << "import \"./cyc_a.drn\"\n";
    }

    RuntimeConfig cfg;
    cfg.sandboxRoot = tmpDir.string();
    cfg.modulePaths.push_back(tmpDir.string());

    std::string mainCode =
        "import \"math_ext\" as me\n"
        "import \"math_ext\" as me2\n"
        "say me.scale(5)\n"
        "say me2.FACTOR\n";
    std::string out = runCode(mainCode, cfg);
    require(out == "50\n10\n", "local module failed: " + out);

    requireThrows<DragonError>([&]() {
        runCode("import \"cyc_a\"", cfg);
    }, "circular module import");

    requireThrows<DragonError>([&]() {
        runCode("import \"../etc/passwd\"", cfg);
    }, "path traversal outside sandbox");

    requireThrows<DragonError>([&]() {
        runCode("import \"https://example.com/evil.drn\"", cfg);
    }, "remote import rejected");

    fs::remove_all(tmpDir);
}

// -------------------- J. DRAGON-15/16/17 BYTECODE, VM PARITY & GC --------------------

TEST_CASE(dragon15_bytecode_serialization_and_validation) {
    auto prog = parse(tokenize("let x = 2 + 3 * 4\nsay x\n", "bc.drn"));
    BytecodeCompiler compiler;
    BytecodeModule mod = compiler.compile(prog, "bc.drn");
    std::string dis = disassembleModule(mod);
    require(dis.find("OP_CONSTANT") != std::string::npos, "disassembly missing OP_CONSTANT");

    std::vector<uint8_t> bytes = serializeBytecode(mod);
    BytecodeModule roundTrip = deserializeBytecode(bytes, "bc.drn");
    require(roundTrip.protos.size() == mod.protos.size(), "proto count mismatch");

    // Corrupted checksum rejected
    auto badChecksum = bytes;
    badChecksum[bytes.size() - 1] ^= 0xFF;
    requireThrows<DragonError>([&]() { deserializeBytecode(badChecksum); }, "corrupted checksum");

    // Truncated file rejected
    std::vector<uint8_t> truncated(bytes.begin(), bytes.begin() + 6);
    requireThrows<DragonError>([&]() { deserializeBytecode(truncated); }, "truncated drnc");
}

TEST_CASE(dragon16_differential_tree_vs_vm_parity) {
    const std::vector<std::string> programs = {
        "say 2 + 3 * 4\nsay (2 + 3) * 4\nsay 10 - 3 - 2\nsay -5 + 3\n",
        "let x = 10\n{ let x = 20\nsay x }\nsay x\n",
        "def fact(n) { if n <= 1 { return 1 }\nreturn n * fact(n - 1) }\nsay fact(6)\n",
        "def makeCounter(s) {\nlet c = s\ndef inc() { c += 1\nreturn c }\nreturn inc\n}\n"
        "let f = makeCounter(10)\nsay f()\nsay f()\n",
        "let sum = 0\nfor i in [1, 2, 3, 4, 5] {\nif i == 3 { continue }\nsum += i\n}\nsay sum\n",
        "let m = {\"a\": 1, \"b\": 2}\nm[\"a\"] += 9\nsay m[\"a\"]\nsay \"b\" in m\n",
        "let sq = fn(x, k = 2) => x * k\nsay sq(5)\nsay sq(5, 3)\n",
        "def sumVar(a, ...rest) { let t = a\nfor r in rest { t += r }\nreturn t }\nsay sumVar(1, 2, 3, 4)\n",
        "struct Vec { x, y\n def normSq() { return this.x * this.x + this.y * this.y } }\n"
        "let v = Vec(3, 4)\nv.x += 1\nsay \"${v.x},${v.y}:${v.normSq()}\"\n",
        "try { throw \"err\" } catch e { say e }\n"
        "try { let z = 1 / 0 } catch e { say e[\"type\"] }\n",
        "import \"std/math\" as m\nimport \"std/collections\" as c\n"
        "say m.round(3.6)\nsay c.map([1, 2, 3], fn(x) => x + 1)\n",
    };

    for (size_t i = 0; i < programs.size(); ++i) {
        std::string treeOut = runCode(programs[i]);
        std::string vmOut = runVmCode(programs[i]);
        require(treeOut == vmOut,
                "Parity mismatch on program #" + std::to_string(i) +
                "\nTree:\n" + treeOut + "\nVM:\n" + vmOut);
    }
}

TEST_CASE(dragon17_vm_gc_reclamation_and_stress) {
    std::string code =
        "def makeGarbage(n) {\n"
        "    let i = 0\n"
        "    let last = 0\n"
        "    while i < n {\n"
        "        let f = fn(x) => x + i\n"
        "        last = f(1)\n"
        "        i += 1\n"
        "    }\n"
        "    return last\n"
        "}\n"
        "say makeGarbage(4000)\n";

    auto prog = parse(tokenize(code, "<gc>"));
    BytecodeCompiler compiler;
    auto mod = compiler.compile(prog, "<gc>");
    DragonVM vm;
    StdoutCapture cap;
    vm.execute(mod);
    require(cap.str() == "4000\n", "GC stress output mismatch: " + cap.str());
    auto st = vm.gcStats();
    require(st.totalCollections > 0 && st.totalReclaimedObjects > 0, "GC did not reclaim objects");
}

// -------------------- K. DRAGON-19..23 PKG MANAGER, DEVTOOLS, LSP --------------------

TEST_CASE(dragon19_package_manager_lifecycle) {
    namespace fs = std::filesystem;
    fs::path tmp = fs::temp_directory_path() / "dragon_pkg_test";
    fs::remove_all(tmp);
    fs::create_directories(tmp / "lib_util");
    fs::create_directories(tmp / "app");

    {
        std::ofstream toml(tmp / "lib_util" / "dragon.toml");
        toml << "[package]\nname = \"lib_util\"\nversion = \"0.1.0\"\nentry = \"util.drn\"\n";
        std::ofstream util(tmp / "lib_util" / "util.drn");
        util << "export def triple(x) { return x * 3 }\n";
    }

    require(PackageManager::initProject((tmp / "app").string(), "demo_app") == 0, "initProject failed");
    require(PackageManager::addDependency((tmp / "app").string(), "lib_util", "../lib_util") == 0, "addDep failed");
    require(fs::exists(tmp / "app" / "dragon.lock"), "dragon.lock missing");
    require(PackageManager::buildProject((tmp / "app").string()) == 0, "buildProject failed");
    require(fs::exists(tmp / "app" / "build" / "demo_app.drnc"), "built .drnc missing");

    fs::remove_all(tmp);
}

TEST_CASE(dragon20_21_22_23_debugger_profiler_fmt_lint_lsp) {
    // Formatter idempotence + comment preservation
    std::string messy = "// header\nlet x=1\nif x>0{\nsay x\n}\n";
    std::string fmt1 = formatDragonSource(messy);
    std::string fmt2 = formatDragonSource(fmt1);
    require(fmt1 == fmt2, "formatter not idempotent");
    require(fmt1.find("// header") != std::string::npos, "formatter dropped comment");
    require(fmt1.find("    say x") != std::string::npos, "formatter indentation failed");

    // Linter rules
    auto warnings = lintDragonSource(
        "let unused = 1\n"
        "let x = 2\n"
        "{\n"
        "    let x = 3\n"
        "    x = x\n"
        "}\n"
        "def f() {\n"
        "    return 1\n"
        "    say 2\n"
        "}\n"
        "say f()\n",
        "lint.drn"
    );
    require(warnings.size() >= 4, "expected unused-var, shadowing, self-assign, unreachable-code");

    // Profiler
    ProfileReport prof = runVmProfiled("def f(n) { if n <= 0 { return 0 }\nreturn f(n - 1) }\nsay f(5)\n", "p.drn");
    require(prof.totalInstructions > 0, "profiler instructions == 0");
    require(!prof.functions.empty() && prof.functions[0].calls == 6, "profiler call count mismatch");
    std::string jsonProf = formatProfileJson(prof);
    require(jsonProf.find("\"total_instructions\"") != std::string::npos, "profiler JSON missing field");

    // Debugger: breakpoint + locals + step + continue
    std::istringstream dbgIn("break 2\nc\nlocals\nbt\nc\n");
    std::ostringstream dbgOut;
    StdoutCapture cap;
    int dbgRc = runCliDebugger("let a = 10\nlet b = 20\nsay a + b\n", "dbg.drn", dbgIn, dbgOut);
    require(dbgRc == 0, "debugger failed");
    require(dbgOut.str().find("Breakpoint set at line 2") != std::string::npos, "debugger breakpoint");
    require(dbgOut.str().find("dbg.drn") != std::string::npos, "debugger backtrace");
    require(cap.str() == "30\n", "debugger program output mismatch");

    // LSP JSON-RPC protocol
    DragonLspServer lsp;
    std::ostringstream lspOut;
    std::string initResp = lsp.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{}}", lspOut);
    require(initResp.find("\"completionProvider\"") != std::string::npos, "LSP initialize missing capabilities");

    std::ostringstream diagOut;
    lsp.handleMessage("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":\"file:///t.drn\",\"text\":\"let x =\"}}}", diagOut);
    require(diagOut.str().find("publishDiagnostics") != std::string::npos, "LSP missing diagnostics");

    // LSP handles invalid syntax in documentSymbol without crashing
    std::ostringstream symOut;
    std::string symResp = lsp.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/documentSymbol\",\"params\":{\"textDocument\":{\"uri\":\"file:///t.drn\"}}}", symOut);
    require(symResp.find("\"result\":[]") != std::string::npos, "LSP crashed on invalid syntax");
}

// -------------------- L. FINAL STABILIZATION REGRESSION TESTS --------------------

TEST_CASE(stabilization_gc_closed_upvalues_bound_methods_and_hof) {
    // Nested closures captured in closed upvalues + bound struct methods + std/collections map
    std::string code =
        "import \"std/collections\" as col\n"
        "struct Acc {\n"
        "    cb\n"
        "    def run(x) { return this.cb(x) }\n"
        "}\n"
        "def makeNested(base) {\n"
        "    let inner = fn(y) => base + y\n"
        "    return fn(z) => inner(z) * 2\n"
        "}\n"
        "let i = 0\n"
        "let last = 0\n"
        "while i < 1500 {\n"
        "    let f = makeNested(i)\n"
        "    let acc = Acc(f)\n"
        "    let res = col.map([1, 2], fn(k) => acc.run(k))\n"
        "    last = res[1]\n"
        "    i += 1\n"
        "}\n"
        "say last\n";

    std::string treeOut = runCode(code);
    std::string vmOut = runVmCode(code);
    require(treeOut == vmOut && treeOut == "3002\n", "GC nested/bound/HOF failed: " + vmOut);
}

TEST_CASE(stabilization_exception_semantics_parity) {
    const std::vector<std::string> excPrograms = {
        // try/finally without catch
        "let log = []\n"
        "def f() {\n"
        "    try { return 42 } finally { push(log, \"fin\") }\n"
        "}\n"
        "say f()\n"
        "say log\n",

        // return inside catch with finally
        "let log = []\n"
        "def f() {\n"
        "    try { throw \"e\" } catch e { push(log, e)\n return 99 } finally { push(log, \"fin\") }\n"
        "}\n"
        "say f()\n"
        "say log\n",

        // break and continue inside try/finally
        "let log = []\n"
        "let i = 0\n"
        "while i < 4 {\n"
        "    i += 1\n"
        "    try {\n"
        "        if i == 2 { continue }\n"
        "        if i == 4 { break }\n"
        "        push(log, i)\n"
        "    } finally {\n"
        "        push(log, \"f\" + str(i))\n"
        "    }\n"
        "}\n"
        "say log\n",

        // exception thrown inside catch caught by outer handler after inner finally
        "let log = []\n"
        "try {\n"
        "    try {\n"
        "        throw \"inner\"\n"
        "    } catch e {\n"
        "        push(log, e)\n"
        "        throw \"from_catch\"\n"
        "    } finally {\n"
        "        push(log, \"inner_fin\")\n"
        "    }\n"
        "} catch outer {\n"
        "    push(log, outer)\n"
        "}\n"
        "say log\n",

        // cross-function unwinding + try/finally rethrow
        "let log = []\n"
        "def boom() {\n"
        "    try { throw \"x\" } finally { push(log, \"boom_fin\") }\n"
        "}\n"
        "try { boom() } catch e { push(log, \"caught:\" + e) }\n"
        "say log\n",
    };

    for (size_t i = 0; i < excPrograms.size(); ++i) {
        std::string treeOut = runCode(excPrograms[i]);
        std::string vmOut = runVmCode(excPrograms[i]);
        require(treeOut == vmOut,
                "Exception parity mismatch #" + std::to_string(i) +
                "\nTree:\n" + treeOut + "\nVM:\n" + vmOut);
    }
}

TEST_CASE(stabilization_bytecode_verifier_rejects_malformed) {
    auto prog = parse(tokenize("let x = 10\nsay x\n", "v.drn"));
    BytecodeCompiler compiler;
    BytecodeModule base = compiler.compile(prog, "v.drn");

    // 1. Invalid opcode
    {
        BytecodeModule m = base;
        m.protos[0].chunk.code[0] = 250;
        requireThrows<DragonError>([&]() { verifyBytecodeModule(m); }, "invalid opcode");
    }
    // 2. Out-of-bounds constant index
    {
        BytecodeModule m = base;
        m.protos[0].chunk.code[1] = 0xFF;
        m.protos[0].chunk.code[2] = 0xFF;
        requireThrows<DragonError>([&]() { verifyBytecodeModule(m); }, "oob constant");
    }
    // 3. Jump out of bounds
    {
        BytecodeModule m = base;
        m.protos[0].chunk.code.insert(m.protos[0].chunk.code.begin(), {static_cast<uint8_t>(OpCode::OP_JUMP), 0xFF, 0x0F});
        m.protos[0].chunk.spans.insert(m.protos[0].chunk.spans.begin(), 3, SourceSpan{});
        requireThrows<DragonError>([&]() { verifyBytecodeModule(m); }, "oob jump");
    }
    // 4. Mid-instruction jump target
    {
        BytecodeModule m = base;
        // OP_CONSTANT is 3 bytes (0, 1, 2). Jumping by offset 1 from a 3-byte OP_JUMP at 0 lands at IP=4 (inside OP_CONSTANT operand!)
        BytecodeModule mj;
        FunctionProto fp;
        fp.name = "bad_jump";
        fp.chunk.constants.push_back(Value(int64_t(1)));
        fp.chunk.write(static_cast<uint8_t>(OpCode::OP_JUMP), SourceSpan{});
        fp.chunk.writeUint16(1, SourceSpan{}); // target = 3 + 1 = 4 (mid-instruction!)
        fp.chunk.write(static_cast<uint8_t>(OpCode::OP_CONSTANT), SourceSpan{});
        fp.chunk.writeUint16(0, SourceSpan{});
        fp.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});
        mj.protos.push_back(std::move(fp));
        requireThrows<DragonError>([&]() { verifyBytecodeModule(mj); }, "mid-instruction jump");
    }
    // 5. Trailing data after valid serialized payload
    {
        auto bytes = serializeBytecode(base);
        bytes.push_back(0x00);
        requireThrows<DragonError>([&]() { deserializeBytecode(bytes); }, "trailing data");
    }
}

TEST_CASE(final_safety_closure_upvalue_and_default_bounds) {
    // 1. OP_CLOSURE with out-of-bounds non-local upvalue index
    {
        BytecodeModule m;
        FunctionProto mainFn;
        mainFn.name = "main";
        mainFn.upvalueCount = 0;
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_CLOSURE), SourceSpan{});
        mainFn.chunk.writeUint16(1, SourceSpan{});
        mainFn.chunk.write(0, SourceSpan{}); // isLocal = 0
        mainFn.chunk.writeUint16(5, SourceSpan{}); // idx = 5 >= mainFn.upvalueCount (0)
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});

        FunctionProto child;
        child.name = "child";
        child.upvalueCount = 1;
        child.upvalues.push_back(UpvalueDesc{false, 5});
        child.chunk.write(static_cast<uint8_t>(OpCode::OP_NULL), SourceSpan{});
        child.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});

        m.protos.push_back(std::move(mainFn));
        m.protos.push_back(std::move(child));
        requireThrows<DragonError>([&]() { verifyBytecodeModule(m); }, "oob non-local upvalue");
    }

    // 2. OP_CLOSURE with out-of-bounds local stack slot at runtime
    {
        BytecodeModule m;
        FunctionProto mainFn;
        mainFn.name = "main";
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_CLOSURE), SourceSpan{});
        mainFn.chunk.writeUint16(1, SourceSpan{});
        mainFn.chunk.write(1, SourceSpan{}); // isLocal = 1
        mainFn.chunk.writeUint16(99, SourceSpan{}); // slot 99 out of stack bounds
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});

        FunctionProto child;
        child.name = "child";
        child.upvalueCount = 1;
        child.upvalues.push_back(UpvalueDesc{true, 99});
        child.chunk.write(static_cast<uint8_t>(OpCode::OP_NULL), SourceSpan{});
        child.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});

        m.protos.push_back(std::move(mainFn));
        m.protos.push_back(std::move(child));
        DragonVM vm;
        requireThrows<DragonError>([&]() { vm.execute(m); }, "oob local upvalue slot");
    }

    // 3. Default parameter thunk with upvalueCount exceeding enclosing function
    {
        BytecodeModule m;
        FunctionProto mainFn;
        mainFn.name = "main";
        mainFn.minArity = 0;
        mainFn.maxArity = 1;
        mainFn.upvalueCount = 0;
        mainFn.defaultProtos.push_back(1);
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_NULL), SourceSpan{});
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});

        FunctionProto defThunk;
        defThunk.name = "main$default_x";
        defThunk.upvalueCount = 2;
        defThunk.upvalues.push_back(UpvalueDesc{false, 0});
        defThunk.upvalues.push_back(UpvalueDesc{false, 1});
        defThunk.chunk.write(static_cast<uint8_t>(OpCode::OP_NULL), SourceSpan{});
        defThunk.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});

        m.protos.push_back(std::move(mainFn));
        m.protos.push_back(std::move(defThunk));
        requireThrows<DragonError>([&]() { verifyBytecodeModule(m); }, "default thunk upvalue mismatch");
    }
}

TEST_CASE(phase3_m1_runtime_stabilization_regressions) {
    // 1. Non-integer slice indices must throw DragonError on both engines (not std::bad_variant_access)
    requireThrows<DragonError>([&]() { runCode("let s = \"hello\"; say s[\"a\":2]"); }, "tree slice non-int start");
    requireThrows<DragonError>([&]() { runVmCode("let s = \"hello\"; say s[\"a\":2]"); }, "vm slice non-int start");
    requireThrows<DragonError>([&]() { runCode("let xs = [1, 2, 3]; say xs[0:1.5]"); }, "tree slice non-int end");
    requireThrows<DragonError>([&]() { runVmCode("let xs = [1, 2, 3]; say xs[0:1.5]"); }, "vm slice non-int end");

    // 2. Logical && and || must return normalized bool values on both engines
    {
        const std::string code =
            "say (0 && 5)\n"
            "say (1 || 5)\n"
            "say (\"a\" && \"b\")\n"
            "say (\"\" || \"z\")\n"
            "say (0 && 5) == false\n"
            "say (\"a\" && \"b\") == true\n";
        std::string treeOut = runCode(code);
        std::string vmOut = runVmCode(code);
        require(treeOut == "false\ntrue\ntrue\ntrue\ntrue\ntrue\n", "tree logical bool normalization: " + treeOut);
        require(vmOut == treeOut, "vm logical bool parity: " + vmOut);
    }

    // 3. Re-entrant native callback (std/collections) exception unwinding to outer try/catch
    {
        const std::string code =
            "import \"std/collections\" as col\n"
            "try {\n"
            "    col.map([1, 2, 3], fn(x) {\n"
            "        if x == 2 { throw \"boom\" }\n"
            "        return x\n"
            "    })\n"
            "    say \"unreachable\"\n"
            "} catch e {\n"
            "    say \"caught: ${e}\"\n"
            "}\n"
            "try {\n"
            "    col.filter([1, 0, 2], fn(x) => (10 / x) > 1)\n"
            "    say \"unreachable2\"\n"
            "} catch e2 {\n"
            "    say \"caught_rt: ${e2[\"type\"]}\"\n"
            "}\n";
        std::string treeOut = runCode(code);
        std::string vmOut = runVmCode(code);
        require(treeOut == "caught: boom\ncaught_rt: runtime\n", "tree re-entrant try/catch: " + treeOut);
        require(vmOut == treeOut, "vm re-entrant try/catch parity: " + vmOut);
    }

    // 4. VM call-stack diagnostic includes call-site filename:line
    {
        bool caught = false;
        try {
            runVmCode("def divide(a, b) {\n    return a / b\n}\nsay divide(10, 0)\n");
        } catch (const DragonError& err) {
            caught = true;
            require(err.category() == ErrorCategory::Runtime, "expected runtime error");
            require(!err.callStack().empty(), "expected non-empty VM call stack");
            require(err.callStack().back().find("divide (<test>:4)") != std::string::npos,
                    "expected call-site line in VM stack frame, got: " + err.callStack().back());
        }
        require(caught, "expected VM division by zero error");
    }

    // 5. Value::toString() across all value kinds and cyclic Map/StructInstance guards
    {
        auto m = std::make_shared<MapData>();
        m->entries[int64_t(1)] = Value(true);
        m->entries[false] = Value(3.5);
        m->entries[std::string("k")] = Value("v");
        m->entries[std::string("n")] = Value();
        m->entries[std::string("self")] = Value(m);
        std::string ms = Value(m).toString();
        require(ms.find("{...}") != std::string::npos, "cyclic map toString guard: " + ms);
        m->entries.clear();

        auto st = std::make_shared<StructType>("Node", std::vector<std::string>{"val", "next"},
                                             std::unordered_map<std::string, CallablePtr>{});
        auto inst = std::make_shared<StructInstance>();
        inst->type = st;
        inst->fields["val"] = Value(int64_t(7));
        inst->fields["next"] = Value(inst);
        require(Value(st).toString() == "<struct Node>", "struct type toString");
        std::string is = Value(inst).toString();
        require(is.find("Node{...}") != std::string::npos, "cyclic struct toString guard: " + is);
        inst->fields.clear();

        auto mod = std::make_shared<ModuleData>();
        mod->name = "m";
        require(Value(mod).toString() == "<module m>", "module toString");
    }

    // 6. Re-entrant finally-throw unwinding and uncaught throw inside invokeClosure
    {
        const std::string code =
            "import \"std/collections\" as col\n"
            "try {\n"
            "    col.map([1, 2], fn(x) {\n"
            "        try {\n"
            "            if x == 2 { throw \"fin_throw\" }\n"
            "        } finally {\n"
            "            say \"fin:${x}\"\n"
            "        }\n"
            "        return x\n"
            "    })\n"
            "} catch e {\n"
            "    say \"outer:${e}\"\n"
            "}\n";
        std::string treeOut = runCode(code);
        std::string vmOut = runVmCode(code);
        require(treeOut == "fin:1\nfin:2\nouter:fin_throw\n", "tree finally-throw in callback: " + treeOut);
        require(vmOut == treeOut, "vm finally-throw in callback parity: " + vmOut);

        requireThrows<DragonError>([&]() {
            runVmCode(
                "import \"std/collections\" as col\n"
                "col.map([1], fn(x) { throw \"uncaught_cb\" })\n");
        }, "uncaught throw in callback");
    }

    // 7. DragonVM::invokeClosure arity > 255 guard
    {
        BytecodeModule m;
        FunctionProto mainFn;
        mainFn.name = "main";
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_NULL), SourceSpan{});
        mainFn.chunk.write(static_cast<uint8_t>(OpCode::OP_RETURN), SourceSpan{});
        m.protos.push_back(std::move(mainFn));

        DragonVM vm;
        GcClosure cl(&m.protos[0]);
        std::vector<Value> tooMany(256, Value(int64_t(1)));
        requireThrows<DragonError>([&]() { vm.invokeClosure(&cl, tooMany, SourceSpan{}); },
                                   "invokeClosure > 255 args");
    }
}

TEST_CASE(phase3_m2_vm_module_system_hardening) {
    namespace fs = std::filesystem;
    fs::path tmpDir = fs::temp_directory_path() / "dragon_vm_mod_m2_test";
    fs::remove_all(tmpDir);
    fs::create_directories(tmpDir / "sub");

    // Module A: default parameters, variadic, closure, module-local global 'state'
    {
        std::ofstream f(tmpDir / "mod_a.drn");
        f << "let state = 100\n"
             "export def greet(name, prefix = \"Hi\") { return \"${prefix}:${name}:${state}\" }\n"
             "export def make_adder(base = 10) { return fn(x = 5) => base + x + state }\n"
             "export def sum_var(init = 1, ...rest) {\n"
             "    let acc = init\n"
             "    for r in rest { acc += r }\n"
             "    return acc\n"
             "}\n"
             "export def bump_state(delta) { state += delta; return state }\n"
             "export def may_throw(flag) { if flag { throw \"mod_a_err\" } return 42 }\n";
    }
    // Module B: also defines module-local 'state', imports mod_a, has its own default params
    {
        std::ofstream f(tmpDir / "mod_b.drn");
        f << "import \"./mod_a.drn\" as a\n"
             "let state = 999\n"
             "export def b_info(tag = \"B\") { return \"${tag}:${state}:${a.greet(\"ok\")}\" }\n"
             "export def use_cb(xs) {\n"
             "    import \"std/collections\" as col\n"
             "    let fn_add = a.make_adder(2)\n"
             "    return col.map(xs, fn_add)\n"
             "}\n";
    }
    // Module C: diamond import of mod_a, counts init via side-effect
    {
        std::ofstream f(tmpDir / "sub/counter.drn");
        f << "export let hits = 0\n"
             "export def inc() { hits += 1; return hits }\n";
    }
    {
        std::ofstream f(tmpDir / "sub/left.drn");
        f << "import \"./counter.drn\" as c\n"
             "export def l() { return c.inc() }\n";
    }
    {
        std::ofstream f(tmpDir / "sub/right.drn");
        f << "import \"./counter.drn\" as c\n"
             "export def r() { return c.inc() }\n";
    }
    // Cyclic modules
    {
        std::ofstream fa(tmpDir / "cyc1.drn");
        fa << "import \"./cyc2.drn\"\n";
        std::ofstream fb(tmpDir / "cyc2.drn");
        fb << "import \"./cyc1.drn\"\n";
    }
    // Failing-init module
    {
        std::ofstream f(tmpDir / "bad_init.drn");
        f << "export let x = 1\n"
             "throw \"init_boom\"\n";
    }
    // Outside-sandbox file
    fs::path outsideFile = fs::temp_directory_path() / "dragon_outside_m2.drn";
    {
        std::ofstream f(outsideFile);
        f << "export const SECRET = 7\n";
    }

    // 1. Differential parity: cross-module defaults, closures, module-local globals, diamond caching, callbacks
    {
        std::string mainPath = (tmpDir / "main.drn").string();
        std::string code =
            "import \"./mod_a.drn\" as a\n"
            "import \"./mod_b.drn\" as b\n"
            "import \"./sub/left.drn\" as l\n"
            "import \"./sub/right.drn\" as r\n"
            "let state = 1\n"
            "say a.greet(\"D\")\n"
            "say a.greet(\"D\", \"Yo\")\n"
            "let add10 = a.make_adder()\n"
            "say add10()\n"
            "say add10(7)\n"
            "say a.sum_var()\n"
            "say a.sum_var(5, 10, 20)\n"
            "say a.bump_state(25)\n"
            "say b.b_info()\n"
            "say \"main_state:${state}\"\n"
            "say l.l()\n"
            "say r.r()\n"
            "say b.use_cb([1, 2, 3])\n"
            "try {\n"
            "    a.may_throw(true)\n"
            "} catch e {\n"
            "    say \"caught:${e}\"\n"
            "}\n";

        auto runFileTree = [&]() {
            auto tokens = tokenize(code, mainPath);
            Program prog = parse(tokens);
            SemanticAnalyzer sem;
            sem.analyze(prog);
            RuntimeConfig cfg;
            cfg.sandboxRoot = tmpDir.string();
            Interpreter interp(cfg);
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                interp.execute(prog);
            } catch (...) {
                std::cout.rdbuf(oldBuf);
                throw;
            }
            std::cout.rdbuf(oldBuf);
            return oss.str();
        };

        std::vector<std::string> vmCalledFns;
        auto runFileVm = [&]() {
            auto tokens = tokenize(code, mainPath);
            Program prog = parse(tokens);
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler compiler;
            BytecodeModule mod = compiler.compile(prog, mainPath);
            RuntimeConfig cfg;
            cfg.sandboxRoot = tmpDir.string();
            DragonVM vm(cfg);
            vm.setCallHook([&](const std::string& fn, bool isEnter) {
                if (isEnter) vmCalledFns.push_back(fn);
            });
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                vm.execute(mod);
            } catch (...) {
                std::cout.rdbuf(oldBuf);
                throw;
            }
            std::cout.rdbuf(oldBuf);
            require(vm.vmModuleCache().size() >= 5, "expected VM native module cache to hold local modules");
            return oss.str();
        };

        std::string treeOut = runFileTree();
        std::string vmOut = runFileVm();
        require(vmOut == treeOut, "M2 cross-module differential mismatch:\nTREE:\n" + treeOut + "\nVM:\n" + vmOut);
        require(std::find(vmCalledFns.begin(), vmCalledFns.end(), "greet") != vmCalledFns.end(),
                "expected mod_a.greet to execute as VM bytecode");
        require(std::find(vmCalledFns.begin(), vmCalledFns.end(), "b_info") != vmCalledFns.end(),
                "expected mod_b.b_info to execute as VM bytecode");
    }

    // 2. Cyclic import, missing import, remote URL, and sandbox traversal rejection on VM
    {
        std::string cycMain = (tmpDir / "cyc_main.drn").string();
        requireThrows<DragonError>([&]() {
            auto prog = parse(tokenize("import \"./cyc1.drn\"", cycMain));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler c;
            DragonVM vm;
            vm.execute(c.compile(prog, cycMain));
        }, "VM cyclic import");

        requireThrows<DragonError>([&]() {
            auto prog = parse(tokenize("import \"./does_not_exist.drn\"", cycMain));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler c;
            DragonVM vm;
            vm.execute(c.compile(prog, cycMain));
        }, "VM missing import");

        requireThrows<DragonError>([&]() {
            auto prog = parse(tokenize("import \"https://example.com/mod.drn\"", cycMain));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler c;
            DragonVM vm;
            vm.execute(c.compile(prog, cycMain));
        }, "VM remote import");

        requireThrows<DragonError>([&]() {
            auto prog = parse(tokenize("import \"../dragon_outside_m2.drn\"", cycMain));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler c;
            RuntimeConfig cfg;
            cfg.sandboxRoot = tmpDir.string();
            DragonVM vm(cfg);
            vm.execute(c.compile(prog, cycMain));
        }, "VM sandbox traversal import");
    }

    // 3. Failed-import cleanup & recovery, plus GC stress over cross-module closures
    {
        std::string recMain = (tmpDir / "rec_main.drn").string();
        std::string recCode =
            "try {\n"
            "    import \"./bad_init.drn\" as bad\n"
            "} catch e {\n"
            "    say \"bad_caught:${e}\"\n"
            "}\n"
            "try {\n"
            "    import \"./bad_init.drn\" as bad2\n"
            "} catch e2 {\n"
            "    say \"bad_retry:${e2}\"\n"
            "}\n"
            "import \"./mod_a.drn\" as a\n"
            "let f = a.make_adder(1)\n"
            "let total = 0\n"
            "for i in range(0, 200) {\n"
            "    let tmp = [i, i + 1, i + 2]\n"
            "    total += f(tmp[0])\n"
            "}\n"
            "say \"gc_total:${total}\"\n";
        auto prog = parse(tokenize(recCode, recMain));
        SemanticAnalyzer sem;
        sem.analyze(prog);
        BytecodeCompiler c;
        DragonVM vm;
        std::ostringstream oss;
        auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
        try {
            vm.execute(c.compile(prog, recMain));
        } catch (...) {
            std::cout.rdbuf(oldBuf);
            throw;
        }
        std::cout.rdbuf(oldBuf);
        std::string expected = "bad_caught:init_boom\nbad_retry:init_boom\ngc_total:40100\n";
        require(oss.str() == expected, "failed-import recovery & GC stress: " + oss.str());
        std::string badCanon = fs::weakly_canonical(tmpDir / "bad_init.drn").string();
        require(vm.vmModuleCache().find(badCanon) == vm.vmModuleCache().end(),
                "failed module must not remain in VM module cache");
    }

    fs::remove_all(tmpDir);
    fs::remove(outsideFile);
}

TEST_CASE(phase3_m3_ast_lsp_and_tooling_coverage) {
    // 1. AST dump coverage across all statement and expression node types
    {
        const std::string fullAstSrc =
            "import \"std/math\" as m\n"
            "export const PI_COPY = m.PI\n"
            "let x = (1 + 2) * -3\n"
            "let flag = !false && (true || false)\n"
            "let arr = [1, 2, 3, 4]\n"
            "let sl1 = arr[1:3]\n"
            "let sl2 = arr[:2]\n"
            "let mp = {\"a\": 1, 2: true}\n"
            "let idx = mp[\"a\"]\n"
            "let interp = \"val=${x}\"\n"
            "x += 1\n"
            "if x > 0 { say x } else { say 0 }\n"
            "while false { break }\n"
            "for i in arr { if i == 2 { continue } }\n"
            "def f(a, ...rest) { return a }\n"
            "let lam = fn(z) => z + 1\n"
            "struct Box { v\n def get() { return this.v } }\n"
            "let b = Box(5)\n"
            "say b.get()\n"
            "try { throw \"e\" } catch err { say err } finally { say \"fin\" }\n";
        Program prog = parse(tokenize(fullAstSrc, "<ast_full.drn>"));
        std::string dumped = dumpAst(prog);
        require(dumped.find("ImportStmt") != std::string::npos, "dumpAst ImportStmt");
        require(dumped.find("ExportStmt") != std::string::npos, "dumpAst ExportStmt");
        require(dumped.find("ConstStmt") != std::string::npos, "dumpAst ConstStmt");
        require(dumped.find("StructStmt") != std::string::npos, "dumpAst StructStmt");
        require(dumped.find("TryStmt") != std::string::npos, "dumpAst TryStmt");
        require(dumped.find("InterpString") != std::string::npos, "dumpAst InterpString");
        require(dumped.find("Slice") != std::string::npos, "dumpAst Slice");
        require(dumped.find("Map") != std::string::npos, "dumpAst Map");
        require(dumped.find("FnExpr") != std::string::npos, "dumpAst FnExpr");
        require(dumped.find("This") != std::string::npos, "dumpAst This");
    }

    // 2. LSP server protocol, diagnostics, symbols, and malformed Content-Length resilience
    {
        auto frameMsg = [](const std::string& body) {
            return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
        };
        std::string streamInput =
            "Content-Length: invalid_number\r\n\r\n"
            "Content-Length: 999999999\r\n\r\n" +
            frameMsg("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\"}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"uri\":\"file:///a.drn\",\"text\":\"def foo() { return 1 }\\nstruct Bar { x }\\nlet z = 2\"}}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/documentSymbol\",\"params\":{\"uri\":\"file:///a.drn\"}}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/completion\"}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/hover\",\"params\":{\"textDocument\":{\"uri\":\"file:///a.drn\"},\"position\":{\"line\":0,\"character\":4}}}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"textDocument/definition\"}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"unknown/method\"}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{\"uri\":\"file:///a.drn\",\"text\":\"let bad = \"}}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didClose\",\"params\":{\"uri\":\"file:///a.drn\"}}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"shutdown\"}") +
            frameMsg("{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");

        std::istringstream in(streamInput);
        std::ostringstream out;
        DragonLspServer srv;
        int rc = srv.run(in, out);
        require(rc == 0, "LSP clean shutdown exit code 0");
        std::string outStr = out.str();
        require(outStr.find("documentSymbolProvider") != std::string::npos, "LSP initialize capabilities");
        require(outStr.find("\"name\":\"foo\"") != std::string::npos, "LSP documentSymbol foo");
        require(outStr.find("\"name\":\"Bar\"") != std::string::npos, "LSP documentSymbol Bar");
        require(outStr.find("Dragon Language Symbol") != std::string::npos, "LSP hover");
        require(outStr.find("publishDiagnostics") != std::string::npos, "LSP diagnostics");

        // Exit without shutdown must return 1
        std::istringstream in2(frameMsg("{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}"));
        std::ostringstream out2;
        DragonLspServer srv2;
        require(srv2.run(in2, out2) == 1, "LSP exit without shutdown returns 1");
    }

    // 3. Builtins success & error boundary coverage
    {
        const std::string code =
            "say len(\"abc\")\n"
            "say len([1, 2])\n"
            "say type(null)\n"
            "say int(\"42\")\n"
            "say int(3.9)\n"
            "say int(true)\n"
            "say float(\"2.5\")\n"
            "say float(false)\n"
            "say bool(\"\")\n"
            "say abs(-7)\n"
            "say abs(-2.5)\n"
            "say min(3, 9)\n"
            "say max([4, 1, 8])\n"
            "say sqrt(16)\n"
            "say pow(2, 5)\n"
            "say floor(3.7)\n"
            "say ceil(3.2)\n"
            "let xs = [1, 2]\n"
            "push(xs, 3)\n"
            "say pop(xs)\n"
            "say slice(xs, 0, 1)\n"
            "say range(5, 0, -2)\n"
            "say upper(\"Abc\")\n"
            "say lower(\"Abc\")\n"
            "say trim(\"  hi  \")\n"
            "say split(\"a,b,c\", \",\")\n"
            "say join([\"x\", \"y\"], \"-\")\n"
            "let m = {\"k\": 1}\n"
            "say keys(m)\n"
            "say values(m)\n"
            "say (\"k\" in m)\n"
            "say utf8_len(\"hi\")\n"
            "say utf8_at(\"hi\", 1)\n"
            "say utf8_slice(\"hello\", 1, 4)\n"
            "say chars(\"ab\")\n";
        std::string treeOut = runCode(code);
        std::string vmOut = runVmCode(code);
        require(vmOut == treeOut, "builtins parity:\n" + treeOut + "\nvs\n" + vmOut);

        // Builtin error paths
        requireThrows<DragonError>([&]() { runCode("len(123)"); }, "len(int)");
        requireThrows<DragonError>([&]() { runCode("int(\"abc\")"); }, "int(invalid)");
        requireThrows<DragonError>([&]() { runCode("float(\"abc\")"); }, "float(invalid)");
        requireThrows<DragonError>([&]() { runCode("sqrt(-1)"); }, "sqrt(-1)");
        requireThrows<DragonError>([&]() { runCode("pop([])"); }, "pop([])");
        requireThrows<DragonError>([&]() { runCode("range(0, 5, 0)"); }, "range step 0");
        requireThrows<DragonError>([&]() { runCode("split(\"a\", \"\")"); }, "split empty sep");
        requireThrows<DragonError>([&]() { runCode("utf8_at(\"a\", 5)"); }, "utf8_at oob");
        requireThrows<DragonError>([&]() { runCode("floor(1.0 / 0.0)"); }, "floor inf");
    }

    // 4. Stdlib modules comprehensive success & error paths (including std/fs sandbox & std/io)
    {
        namespace fs = std::filesystem;
        fs::path tmpDir = fs::temp_directory_path() / "dragon_stdlib_m3_test";
        fs::remove_all(tmpDir);
        fs::create_directories(tmpDir);
        std::string mainFile = (tmpDir / "std_test.drn").string();
        std::string dataFile = (tmpDir / "note.txt").string();
        std::string outsideFile = (fs::temp_directory_path() / "dragon_outside_m3.txt").string();

        const std::string code =
            "import \"std/math\" as m\n"
            "import \"std/strings\" as s\n"
            "import \"std/collections\" as c\n"
            "import \"std/json\" as j\n"
            "import \"std/path\" as p\n"
            "import \"std/fs\" as fs\n"
            "import \"std/datetime\" as dt\n"
            "import \"std/random\" as rng\n"
            "import \"std/testing\" as t\n"
            "import \"std/io\" as io\n"
            "say m.round(2.6)\n"
            "say m.sin(0.0)\n"
            "say m.cos(0.0)\n"
            "say m.tan(0.0)\n"
            "say m.log(1.0)\n"
            "say m.clamp(15, 0, 10)\n"
            "say s.starts_with(\"dragon\", \"dra\")\n"
            "say s.ends_with(\"dragon\", \"gon\")\n"
            "say s.find(\"dragon\", \"ag\")\n"
            "say s.replace(\"a_b_a\", \"a\", \"x\")\n"
            "say c.reverse([1, 2, 3])\n"
            "say c.sort([3, 1, 2])\n"
            "say p.join(\"a\", \"b.drn\")\n"
            "say p.dirname(\"/a/b/c.drn\")\n"
            "say p.ext(\"c.drn\")\n"
            "fs.write_text(\"" + dataFile + "\", \"hello_m3\")\n"
            "say fs.exists(\"" + dataFile + "\")\n"
            "say fs.read_text(\"" + dataFile + "\")\n"
            "t.assert_true(dt.now_ms() > 0)\n"
            "t.assert_true(dt.now_sec() > 0)\n"
            "rng.seed(7)\n"
            "let rf = rng.rand_float()\n"
            "t.assert_true(rf >= 0.0 && rf <= 1.0)\n"
            "io.println(\"io_ok\")\n";

        auto runInSandbox = [&](bool useVm) {
            Program prog = parse(tokenize(code, mainFile));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            RuntimeConfig cfg;
            cfg.sandboxRoot = tmpDir.string();
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            try {
                if (useVm) {
                    BytecodeCompiler comp;
                    DragonVM vm(cfg);
                    vm.execute(comp.compile(prog, mainFile));
                } else {
                    Interpreter interp(cfg);
                    interp.execute(prog);
                }
            } catch (...) {
                std::cout.rdbuf(oldBuf);
                throw;
            }
            std::cout.rdbuf(oldBuf);
            return oss.str();
        };
        std::string treeOut = runInSandbox(false);
        std::string vmOut = runInSandbox(true);
        require(vmOut == treeOut, "stdlib parity mismatch");

        // Stdlib error paths
        requireThrows<DragonError>([&]() { runCode("import \"std/nonexistent\" as x"); }, "unknown stdlib");
        requireThrows<DragonError>([&]() { runCode("import \"std/random\" as r; r.rand_int(10, 1)"); }, "rand_int min>max");
        requireThrows<DragonError>([&]() { runCode("import \"std/testing\" as t; t.assert_eq(1, 2)"); }, "assert_eq fail");
        requireThrows<DragonError>([&]() { runCode("import \"std/testing\" as t; t.assert_true(false)"); }, "assert_true fail");
        requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j; j.parse(\"{bad\")"); }, "json bad");
        requireThrows<DragonError>([&]() {
            Program prog = parse(tokenize("import \"std/fs\" as fs; fs.read_text(\"" + outsideFile + "\")", mainFile));
            RuntimeConfig cfg;
            cfg.sandboxRoot = tmpDir.string();
            Interpreter interp(cfg);
            interp.execute(prog);
        }, "std/fs outside sandbox");

        fs::remove_all(tmpDir);
    }

    // 5. Bytecode serialization & verifier error paths
    {
        std::vector<uint8_t> badMagic = {'B', 'A', 'D', '!', 1, 0, 0, 0};
        requireThrows<DragonError>([&]() { deserializeBytecode(badMagic, "<bad>"); }, "bad drnc magic");
        std::vector<uint8_t> tooShort = {'D', 'R', 'N', 'C'};
        requireThrows<DragonError>([&]() { deserializeBytecode(tooShort, "<short>"); }, "truncated drnc");
    }
}

TEST_CASE(phase4_m1_bytecode_optimizer_passes_and_parity) {
    auto compileWith = [](const std::string& src, OptimizationLevel lvl, OptimizationStats* outStats = nullptr) {
        Program prog = parse(tokenize(src, "<opt_test.drn>"));
        SemanticAnalyzer sem;
        sem.analyze(prog);
        BytecodeCompiler comp(lvl);
        BytecodeModule mod = comp.compile(prog, "<opt_test.drn>");
        if (outStats) *outStats = comp.stats();
        return mod;
    };

    auto execVm = [](const BytecodeModule& mod, OptimizationLevel lvl) {
        DragonVM vm;
        vm.setOptimizationLevel(lvl);
        std::ostringstream oss;
        auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
        try {
            vm.execute(mod);
        } catch (...) {
            std::cout.rdbuf(oldBuf);
            throw;
        }
        std::cout.rdbuf(oldBuf);
        return oss.str();
    };

    // 1. Constant folding (binary int, unary, string concat, bool cmp) + overflow safety
    {
        const std::string src =
            "say (2 + 3 * 4)\n"
            "say (-(-7))\n"
            "say (!false)\n"
            "say (\"dra\" + \"gon\")\n"
            "say (10 > 3)\n"
            "say (true == false)\n"
            "try { say (9223372036854775807 + 1) } catch e { say e[\"type\"] }\n"
            "try { say (10 / 0) } catch e2 { say e2[\"type\"] }\n";
        OptimizationStats st0, st1;
        auto m0 = compileWith(src, OptimizationLevel::O0, &st0);
        auto m1 = compileWith(src, OptimizationLevel::O1, &st1);
        require(st1.constantFolds >= 5, "expected constant folds in -O1");
        require(st1.instructionsAfter < st0.instructionsAfter, "expected fewer instructions in -O1");
        std::string treeOut = runCode(src);
        std::string vm0Out = execVm(m0, OptimizationLevel::O0);
        std::string vm1Out = execVm(m1, OptimizationLevel::O1);
        require(vm0Out == treeOut && vm1Out == treeOut, "constant folding 3-way parity");
    }

    // 2. Conservative const propagation & control-flow simplification
    {
        const std::string src =
            "def f() {\n"
            "    const A = 10\n"
            "    const B = 20\n"
            "    if true {\n"
            "        return A + B\n"
            "    } else {\n"
            "        return 999\n"
            "    }\n"
            "    return 1234\n"
            "}\n"
            "def g() {\n"
            "    while false { say \"dead\" }\n"
            "    return 7\n"
            "}\n"
            "say f()\n"
            "say g()\n";
        OptimizationStats st0, st1;
        auto m0 = compileWith(src, OptimizationLevel::O0, &st0);
        auto m1 = compileWith(src, OptimizationLevel::O1, &st1);
        require(st1.constPropagations >= 2, "expected const propagation");
        require(st1.controlFlowSimplified >= 2, "expected constant-condition simplification");
        require(st1.deadCodeEliminated >= 1, "expected dead-code elimination");
        require(st1.instructionsAfter < st0.instructionsAfter, "expected smaller bytecode");
        std::string treeOut = runCode(src);
        require(execVm(m0, OptimizationLevel::O0) == treeOut, "-O0 control-flow parity");
        require(execVm(m1, OptimizationLevel::O1) == treeOut, "-O1 control-flow parity");
    }

    // 3. Peephole, redundant stack ops, and double-negation elimination on booleans
    {
        const std::string src =
            "123\n"
            "true\n"
            "null\n"
            "def check(a, b) { return (a < b) && (b > 0) }\n"
            "say check(2, 5)\n"
            "say check(5, 2)\n"
            "say (!(!check(1, 3)))\n";
        OptimizationStats st0, st1;
        auto m0 = compileWith(src, OptimizationLevel::O0, &st0);
        auto m1 = compileWith(src, OptimizationLevel::O1, &st1);
        require(st1.peepholeApplied >= 3, "expected peephole transformations");
        std::string treeOut = runCode(src);
        require(execVm(m0, OptimizationLevel::O0) == treeOut, "-O0 peephole parity");
        require(execVm(m1, OptimizationLevel::O1) == treeOut, "-O1 peephole parity");
    }

    // 4. Signed-zero (-0.0 vs +0.0) & mutable object identity preserved
    {
        const std::string src =
            "let xs = [1, 2]\n"
            "let ys = [1, 2]\n"
            "push(xs, 3)\n"
            "say len(xs)\n"
            "say len(ys)\n"
            "let a = 0.0\n"
            "let b = -0.0\n"
            "say (a == b)\n"
            "say (str(a))\n"
            "say (str(b))\n";
        OptimizationStats st1;
        auto m0 = compileWith(src, OptimizationLevel::O0);
        auto m1 = compileWith(src, OptimizationLevel::O1, &st1);
        std::string treeOut = runCode(src);
        require(execVm(m0, OptimizationLevel::O0) == treeOut, "-O0 mutable/signed-zero parity");
        require(execVm(m1, OptimizationLevel::O1) == treeOut, "-O1 mutable/signed-zero parity");
    }

    // 5. Try/catch/finally jump remapping integrity under -O1
    {
        const std::string src =
            "def work(flag) {\n"
            "    try {\n"
            "        if flag { throw \"err\" }\n"
            "        return 1\n"
            "    } catch e {\n"
            "        say \"caught:${e}\"\n"
            "        return 2\n"
            "    } finally {\n"
            "        say \"fin:${flag}\"\n"
            "    }\n"
            "}\n"
            "say work(false)\n"
            "say work(true)\n";
        auto m0 = compileWith(src, OptimizationLevel::O0);
        auto m1 = compileWith(src, OptimizationLevel::O1);
        std::string treeOut = runCode(src);
        require(execVm(m0, OptimizationLevel::O0) == treeOut, "-O0 try/finally parity");
        require(execVm(m1, OptimizationLevel::O1) == treeOut, "-O1 try/finally parity");
    }

    // 6. Optimization stats formatter & serialization round-trip of -O1 module
    {
        OptimizationStats st1;
        auto m1 = compileWith("say (1 + 2 + 3 + 4)\n", OptimizationLevel::O1, &st1);
        std::string formatted = formatOptimizationStats(st1, OptimizationLevel::O1);
        require(formatted.find("[OPT] level=-O1") != std::string::npos, "formatOptimizationStats header");
        auto bytes = serializeBytecode(m1);
        auto roundTrip = deserializeBytecode(bytes, "<opt_rt.drnc>");
        require(execVm(roundTrip, OptimizationLevel::O1) == "10\n", "-O1 .drnc round-trip");
    }
}

TEST_CASE(phase4_m2_vm_execution_and_gc_stress) {
    // 1. In-place integer fast paths & overflow/div-by-zero checks across both -O0 and -O1
    {
        const std::string src =
            "let acc = 0\n"
            "let i = 0\n"
            "while i < 2000 {\n"
            "    acc += (i * 3 - 1) % 97\n"
            "    if (i >= 100) && (i <= 105) { acc -= 1 }\n"
            "    i += 1\n"
            "}\n"
            "say acc\n"
            "say (10 / 3)\n"
            "say (10 == 10)\n"
            "say (10 != 11)\n"
            "try { say (9223372036854775807 + 1) } catch e { say e[\"type\"] }\n"
            "try { say (-9223372036854775807 - 1) - 1 } catch e2 { say e2[\"type\"] }\n"
            "try { say (10 % 0) } catch e3 { say e3[\"type\"] }\n"
            "try { say (10 / 0) } catch e4 { say e4[\"type\"] }\n";
        std::string treeOut = runCode(src);
        std::string vm0Out = runVmCode(src);
        require(vm0Out == treeOut, "M2 fast-path arithmetic parity:\n" + treeOut + "\nvs\n" + vm0Out);
    }

    // 2. Deep recursion & instrumentation counters (callsExecuted, peakStackSize, maxCallDepthSeen, GcStats)
    {
        const std::string src =
            "def countdown(n) {\n"
            "    if n <= 0 { return 0 }\n"
            "    return 1 + countdown(n - 1)\n"
            "}\n"
            "say countdown(120)\n";
        Program prog = parse(tokenize(src, "<deep_m2.drn>"));
        SemanticAnalyzer sem;
        sem.analyze(prog);
        BytecodeCompiler comp(OptimizationLevel::O1);
        DragonVM vm;
        vm.setOptimizationLevel(OptimizationLevel::O1);
        std::ostringstream oss;
        auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
        vm.execute(comp.compile(prog, "<deep_m2.drn>"));
        std::cout.rdbuf(oldBuf);
        require(oss.str() == "120\n", "deep countdown result");
        require(vm.callsExecuted() == 121, "callsExecuted == 121");
        require(vm.maxCallDepthSeen() >= 121, "maxCallDepthSeen >= 121");
        require(vm.stepsExecuted() > 500, "stepsExecuted populated");
        require(vm.gcStats().totalAllocations >= 1, "totalAllocations tracked");
        require(vm.gcStats().peakBytesAllocated >= vm.gcStats().bytesAllocated, "peakBytesAllocated >= bytesAllocated");
    }

    // 3. Heavy closure allocation stress verifying GC tracking and no corruption
    {
        const std::string src =
            "def make_fn(k) { return fn(x) => x + k }\n"
            "let sum = 0\n"
            "let i = 0\n"
            "while i < 1500 {\n"
            "    let f = make_fn(i)\n"
            "    sum += f(1)\n"
            "    i += 1\n"
            "}\n"
            "say sum\n";
        std::string treeOut = runCode(src);
        std::string vmOut = runVmCode(src);
        require(vmOut == treeOut && treeOut == "1125750\n", "M2 GC closure stress parity: " + vmOut);
    }
}

TEST_CASE(phase4_m3_fast_path_fallbacks_and_coverage) {
    // 1. Exercise non-int fallback branches of EVERY in-place integer fast path in vm.cpp
    {
        const std::string src =
            "let f = 2.5\n"
            "let i = 3\n"
            "say (f + i)\n"
            "say (f - 0.5)\n"
            "say (f * 2.0)\n"
            "say (f / 0.5)\n"
            "say (\"a\" + \"b\")\n"
            "say ([1] + [2])\n"
            "say (f == 2.5)\n"
            "say (f != 3.0)\n"
            "say (f < 3.0)\n"
            "say (f <= 2.5)\n"
            "say (f > 2.0)\n"
            "say (f >= 2.5)\n"
            "say (\"a\" < \"b\")\n"
            "say (null == null)\n"
            "say (-f)\n"
            "say (+f)\n"
            "say (+i)\n"
            "let inf = pow(10.0, 308.0) * 10.0\n"
            "let nan = inf - inf\n"
            "say (nan == nan)\n"
            "say (nan != nan)\n"
            "say (nan < 1.0)\n"
            "say (0.0 == -0.0)\n"
            "try { say (f % 1.0) } catch e { say e[\"type\"] }\n"
            "try { say (f / 0.0) } catch e2 { say e2[\"type\"] }\n"
            "try { say (-\"bad\") } catch e3 { say e3[\"type\"] }\n"
            "try { say (+\"bad\") } catch e4 { say e4[\"type\"] }\n"
            "try { say ((9223372036854775807) * 2) } catch e5 { say e5[\"type\"] }\n"
            "try { say ((-9223372036854775807 - 1) / -1) } catch e6 { say e6[\"type\"] }\n"
            "try { say ((-9223372036854775807 - 1) % -1) } catch e7 { say e7[\"type\"] }\n"
            "try { say (-(-9223372036854775807 - 1)) } catch e8 { say e8[\"type\"] }\n"
            "try { say (\"x\" - 1) } catch e9 { say e9[\"type\"] }\n";
        std::string treeOut = runCode(src);
        Program prog = parse(tokenize(src, "<m3_fp.drn>"));
        SemanticAnalyzer sem;
        sem.analyze(prog);
        for (OptimizationLevel lvl : {OptimizationLevel::O0, OptimizationLevel::O1}) {
            BytecodeCompiler comp(lvl);
            DragonVM vm;
            vm.setOptimizationLevel(lvl);
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            vm.execute(comp.compile(prog, "<m3_fp.drn>"));
            std::cout.rdbuf(oldBuf);
            require(oss.str() == treeOut, "M3 fast-path fallback parity failed");
        }
    }

    // 2. Verify SourceSpan diagnostic lifetime on zero-copy reference binding
    {
        bool caught = false;
        try {
            runVmCode("let x = 1\nlet y = 0\nsay (x / y)\n");
        } catch (const DragonError& err) {
            caught = true;
            require(err.span().line == 3, "expected error on line 3");
            require(err.span().filename == "<test>", "expected filename preserved in span");
        }
        require(caught, "expected runtime error for SourceSpan verification");
    }

    // 3. Bytecode format version compatibility rejection
    {
        std::vector<uint8_t> badVer = {'D', 'R', 'N', 'C', 99, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        requireThrows<DragonError>([&]() { deserializeBytecode(badVer, "<bad_ver.drnc>"); },
                                   "incompatible drnc version rejected");
    }
}

TEST_CASE(phase5_m1_data_stdlib_and_improvements) {
    auto run3Way = [](const std::string& code, const std::string& expected) {
        std::string treeOut = runCode(code);
        require(treeOut == expected, "tree-walk output mismatch:\nGOT:\n" + treeOut + "\nEXPECTED:\n" + expected);
        for (OptimizationLevel lvl : {OptimizationLevel::O0, OptimizationLevel::O1}) {
            auto prog = parse(tokenize(code, "<p5m1.drn>"));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler comp(lvl);
            DragonVM vm;
            vm.setOptimizationLevel(lvl);
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            vm.execute(comp.compile(prog, "<p5m1.drn>"));
            std::cout.rdbuf(oldBuf);
            require(oss.str() == expected, "VM parity mismatch for Phase 5 M1");
        }
    };

    // std/bytes
    run3Way(R"DRN(
import "std/bytes" as b
let raw = b.from_utf8("Hi!")
let z = b.zeros(2)
let c = b.concat(raw, z)
let sl = b.slice(c, 0, 2)
let enc = b.from_int(4660, 2, "big")
let dec = b.to_int(enc, "big", false)
let sdec = b.to_int(b.from_list([255, 254]), "big", true)
say b.len(c)
say b.to_utf8(sl)
say b.equals(b.from_list([72, 105]), sl)
say b.compare(b.from_list([1, 2]), b.from_list([1, 3]))
say dec
say sdec
)DRN",
            "5\nHi\ntrue\n-1\n4660\n-2\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_list([256])\n"); },
                               "bytes.from_list rejects >255");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_utf8([255, 254])\n"); },
                               "bytes.to_utf8 rejects invalid UTF-8");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.zeros(-1)\n"); },
                               "bytes.zeros rejects negative");

    // std/encoding
    run3Way(R"DRN(
import "std/encoding" as enc
import "std/bytes" as b
let data = b.from_list([0, 1, 255, 65])
let b64 = enc.base64_encode(data)
let hx = enc.hex_encode(data)
let ue = enc.url_encode("a b+c%10")
say b64
say b.equals(data, enc.base64_decode(b64))
say hx
say b.equals(data, enc.hex_decode(hx))
say ue
say enc.url_decode(ue)
)DRN",
            "AAH/QQ==\ntrue\n0001ff41\ntrue\na%20b%2Bc%2510\na b+c%10\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.base64_decode(\"abc\")\n"); },
                               "base64_decode rejects invalid length");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.base64_decode(\"ab=c\")\n"); },
                               "base64_decode rejects invalid padding");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.hex_decode(\"abc\")\n"); },
                               "hex_decode rejects odd length");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.hex_decode(\"zz\")\n"); },
                               "hex_decode rejects invalid hex");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.url_decode(\"%ZZ\")\n"); },
                               "url_decode rejects invalid percent");

    // std/csv
    run3Way(R"DRN(
import "std/csv" as csv
let text = "name,note\n\"Alice, A.\",\"line1\n\"\"quoted\"\"\"\nBob,\n"
let rows = csv.parse(text)
let recs = csv.parse_with_headers(text)
say len(rows)
say recs[0]["name"]
say recs[0]["note"]
say recs[1]["note"]
say csv.stringify([["a,b", "c\"d"], ["1", "2"]])
)DRN",
            "3\nAlice, A.\nline1\n\"quoted\"\n\n\"a,b\",\"c\"\"d\"\n1,2\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse(\"\\\"unclosed\")\n"); },
                               "csv.parse rejects unclosed quote");

    // std/regex (Thompson NFA: bounded & linear-time)
    run3Way(R"DRN(
import "std/regex" as re
say re.is_match("^a+b$", "aaab")
say re.is_match("(a+)+b", "aaaaaaaaaaaaaaaaaaaaaac")
let m = re.find("\\d+", "id=42, next=99")
say m["match"]
say m["start"]
let all = re.find_all("\\w+", "one two three", 2)
say len(all)
say all[1]
say re.replace("\\d+", "a1b22c", "X")
say len(re.split(",\\s*", "a, b, c"))
)DRN",
            "true\nfalse\n42\n3\n2\ntwo\naXbXc\n3\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"[abc\", \"a\")\n"); },
                               "regex rejects unclosed char class");

    // std/statistics
    run3Way(R"DRN(
import "std/statistics" as st
let xs = [2, 4, 4, 4, 5, 5, 7, 9]
say st.count(xs)
say st.sum(xs)
say st.mean(xs)
say st.median(xs)
say st.min(xs)
say st.max(xs)
say st.variance(xs)
say st.stddev(xs)
say st.sample_variance([1, 2, 3])
say st.sample_stddev([1, 2, 3])
say st.percentile([10, 20, 30, 40], 50)
)DRN",
            "8\n40\n5\n4.5\n2\n9\n4\n2\n1\n1\n25\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.mean([])\n"); },
                               "statistics.mean rejects empty list");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.sample_variance([1])\n"); },
                               "statistics.sample_variance requires >= 2");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.percentile([1, 2], 101)\n"); },
                               "statistics.percentile rejects >100");

    // Existing module improvements & defect fixes
    run3Way(R"DRN(
import "std/strings" as s
import "std/collections" as col
import "std/math" as m
say s.repeat("ab", 3)
say s.pad_left("7", 3, "0")
say s.pad_right("hi", 4, ".")
say len(s.split_lines("a\r\nb\nc"))
say m.gcd(48, 18)
say m.lcm(12, 18)
say m.round(2.6)
say col.unique([1, 2, 1, 3, 2])
let freq = col.frequencies(["a", "b", "a"])
say freq["a"]
let sorted = col.sort_by(["bb", "a", "ccc"], fn(x) { return len(x) })
say sorted
let grp = col.group_by([1, 2, 3, 4], fn(x) { return x % 2 })
say len(grp[0])
)DRN",
            "ababab\n007\nhi..\n3\n6\n36\n3\n[1, 2, 3]\n2\n[\"a\", \"bb\", \"ccc\"]\n2\n");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/json\" as j\nlet a = []\npush(a, a)\nj.stringify(a)\n");
    }, "json.stringify rejects cyclic list");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/json\" as j\nlet m = {}\nm[\"self\"] = m\nj.stringify(m)\n");
    }, "json.stringify rejects cyclic map");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/math\" as m\nm.round(m.exp(1000) - m.exp(1000))\n");
    }, "math.round rejects NaN");
}

TEST_CASE(phase5_m1_acceptance_edge_cases) {
    auto run3Way = [](const std::string& code, const std::string& expected) {
        std::string treeOut = runCode(code);
        require(treeOut == expected, "tree-walk output mismatch:\nGOT:\n" + treeOut + "\nEXPECTED:\n" + expected);
        for (OptimizationLevel lvl : {OptimizationLevel::O0, OptimizationLevel::O1}) {
            auto prog = parse(tokenize(code, "<p5m1_acc.drn>"));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler comp(lvl);
            DragonVM vm;
            vm.setOptimizationLevel(lvl);
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            vm.execute(comp.compile(prog, "<p5m1_acc.drn>"));
            std::cout.rdbuf(oldBuf);
            require(oss.str() == expected, "VM parity mismatch for Phase 5 M1 acceptance");
        }
    };

    // std/bytes: multi-byte UTF-8, endianness, slice/compare, and error paths
    run3Way(R"DRN(
import "std/bytes" as b
let s = b.to_utf8([65, 195, 169, 226, 130, 172])
let u = b.from_utf8(s)
say b.to_utf8(u)
say b.len(u)
say b.slice(u, -5, 2)
say b.compare([1, 2], [1, 3])
say b.compare([1, 3], [1, 2])
say b.compare([1, 2], [1, 2])
let le = b.from_int(-1, 2, "little")
say le
say b.to_int(le, "little", true)
say b.to_int(le, "little", false)
let be8 = b.from_int(123456789, 8, "big")
say b.to_int(be8, "big", true)
say b.to_int(be8, "big", false)
)DRN",
            "A\xc3\xa9\xe2\x82\xac\n6\n[65, 195]\n-1\n1\n0\n[255, 255]\n-1\n65535\n123456789\n123456789\n");
    // 4-byte UTF-8
    run3Way(R"DRN(
import "std/bytes" as b
let f = [240, 159, 144, 137]
say b.len(b.from_utf8(b.to_utf8(f)))
)DRN",
            "4\n");

    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_utf8(123)\n"); }, "bytes.from_utf8 non-string");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_list(123)\n"); }, "bytes.from_list non-list");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_list([\"x\"])\n"); }, "bytes.from_list non-int");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_list([256])\n"); }, "bytes.from_list >255");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.zeros(-1)\n"); }, "bytes.zeros negative");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.zeros(20000000)\n"); }, "bytes.zeros >16MiB");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.slice([1], \"a\", 1)\n"); }, "bytes.slice non-int");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_utf8([128])\n"); }, "bytes.to_utf8 lone continuation");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_utf8([194])\n"); }, "bytes.to_utf8 truncated 2-byte");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_utf8([192, 128])\n"); }, "bytes.to_utf8 overlong 2-byte");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_utf8([237, 160, 128])\n"); }, "bytes.to_utf8 surrogate");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_utf8([244, 144, 128, 128])\n"); }, "bytes.to_utf8 >U+10FFFF");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_int(\"a\", 1, \"big\")\n"); }, "bytes.from_int non-int");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_int(0, 9, \"big\")\n"); }, "bytes.from_int bad size");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_int(300, 1, \"big\")\n"); }, "bytes.from_int overflow");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_int(0, 1, \"mid\")\n"); }, "bytes.from_int bad endian");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.from_int(0, 1, 99)\n"); }, "bytes.from_int non-str endian");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_int([], \"big\")\n"); }, "bytes.to_int empty");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_int([1], \"big\", 1)\n"); }, "bytes.to_int non-bool signed");
    requireThrows<DragonError>([&]() { runCode("import \"std/bytes\" as b\nb.to_int([255, 0, 0, 0, 0, 0, 0, 0], \"big\", false)\n"); }, "bytes.to_int u64 overflow");

    // std/encoding: edge cases & malformed inputs
    run3Way(R"DRN(
import "std/encoding" as enc
say enc.base64_decode("")
say enc.hex_decode("000aFF")
say enc.url_encode("-_.~ ")
say enc.url_decode("%2f%2F")
)DRN",
            "[]\n[0, 10, 255]\n-_.~%20\n//\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.base64_decode(1)\n"); }, "base64_decode non-string");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.base64_decode(\"AA==AAAA\")\n"); }, "base64_decode padding before end");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.base64_decode(\"!!!!\")\n"); }, "base64_decode invalid char");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.base64_decode(\"AA!=\")\n"); }, "base64_decode invalid c2");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.hex_decode(1)\n"); }, "hex_decode non-string");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.url_encode(1)\n"); }, "url_encode non-string");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.url_decode(1)\n"); }, "url_decode non-string");
    requireThrows<DragonError>([&]() { runCode("import \"std/encoding\" as enc\nenc.url_decode(\"%1\")\n"); }, "url_decode truncated");

    // std/csv: empty, custom delimiter, CRLF, column/row limits, malformed quotes
    run3Way(R"DRN(
import "std/csv" as csv
say csv.parse("")
say csv.parse("a;b\r\nc;\"d;e\"\r\n", ";")
say csv.stringify([[1, true], ["x\ny", "z"]])
)DRN",
            "[]\n[[\"a\", \"b\"], [\"c\", \"d;e\"]]\n1,true\n\"x\ny\",z\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse(1)\n"); }, "csv.parse non-string");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse(\"a\", \"\")\n"); }, "csv.parse empty delim");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse(\"a\", \"\\\"\")\n"); }, "csv.parse quote delim");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse(\"\\\"a\\\"b\")\n"); }, "csv.parse char after quote");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse(\"a\\\"b\")\n"); }, "csv.parse quote in unquoted");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse_with_headers(\"\")\n"); }, "csv.parse_with_headers empty");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.parse_with_headers(\"a,b\\n1\")\n"); }, "csv.parse_with_headers col mismatch");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.stringify(1)\n"); }, "csv.stringify non-list");
    requireThrows<DragonError>([&]() { runCode("import \"std/csv\" as csv\ncsv.stringify([1])\n"); }, "csv.stringify non-list row");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/csv\" as csv\nimport \"std/strings\" as s\ncsv.parse(s.repeat(\"a,\", 1001))\n");
    }, "csv.parse >1000 cols");

    // std/regex: escapes, anchors, zero-length matches, adversarial linear-time, limits
    run3Way(R"DRN(
import "std/regex" as re
say re.find("xyz", "abc")
say re.is_match("^[^0-9]\\w\\W\\s\\S\\D\\n\\t$", "a_!\nX\t\n\t")
say re.is_match("colou?r", "color")
say re.is_match("[\\d_]+", "12_34")
say re.find_all("", "ab")
say re.replace("", "ab", "-")
say re.split("", "ab")
say re.replace("(ab|)", "a", "X")
say re.split(",", "a,b,c", 1)
)DRN",
            "null\ntrue\ntrue\ntrue\n[\"\", \"\", \"\"]\n-a-b-\n[\"\", \"\", \"\"]\nXaX\n[\"a\", \"b,c\"]\n");
    // Adversarial linear-time test: a*b on 50,000 'a's must finish quickly
    run3Way(R"DRN(
import "std/regex" as re
import "std/strings" as s
let big = s.repeat("a", 50000)
say re.is_match("a*b", big)
)DRN",
            "false\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(1, \"a\")\n"); }, "regex non-string");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"(abc\", \"a\")\n"); }, "regex unclosed (");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"abc)\", \"a\")\n"); }, "regex unexpected )");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"(?:abc)\", \"a\")\n"); }, "regex lookaround/group");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"a{2}\", \"aa\")\n"); }, "regex {m,n}");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"\\\\1\", \"a\")\n"); }, "regex backreference");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"*a\", \"a\")\n"); }, "regex dangling *");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"[z-a]\", \"a\")\n"); }, "regex invalid range");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"[\\\\\", \"a\")\n"); }, "regex unterminated class escape");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.is_match(\"abc\\\\\", \"a\")\n"); }, "regex trailing backslash");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.find_all(\"a\", \"a\", -1)\n"); }, "regex negative max_matches");
    requireThrows<DragonError>([&]() { runCode("import \"std/regex\" as re\nre.split(\"a\", \"a\", -1)\n"); }, "regex negative max_splits");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/regex\" as re\nimport \"std/strings\" as s\nlet big = s.repeat(\"a\", 5000)\nre.replace(\"a\", big, big)\n");
    }, "regex.replace output >16MiB");

    // std/statistics: NaN, Inf, overflow, single-element percentile
    run3Way(R"DRN(
import "std/statistics" as st
say st.percentile([42], 50)
)DRN",
            "42\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.mean(1)\n"); }, "statistics non-list");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.mean([\"a\"])\n"); }, "statistics non-num");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nimport \"std/math\" as m\nst.mean([m.exp(1000) - m.exp(1000)])\n"); }, "statistics NaN");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nimport \"std/math\" as m\nst.mean([m.exp(1000)])\n"); }, "statistics Inf");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.sum([1e308, 1e308])\n"); }, "statistics.sum overflow");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.variance([-1e308, 1e308])\n"); }, "statistics.variance overflow");
    requireThrows<DragonError>([&]() { runCode("import \"std/statistics\" as st\nst.sample_stddev([1])\n"); }, "statistics.sample_stddev <2");

    // std/json escapes, errors, NaN/Inf, depth; std/collections callback exceptions
    run3Way(R"DRN(
import "std/json" as j
import "std/collections" as col
import "std/math" as m
let parsed = j.parse("{\"s\":\"\\\"\\\\\\/\\b\\f\\n\\r\\t\\u0041\\u03b1\\u20ac\"}")
say parsed["s"]
say j.stringify([m.exp(1000) - m.exp(1000), m.exp(1000)])
let caught = false
try {
    col.map([1, 2], fn(x) { throw "boom" })
} catch e {
    caught = true
}
say caught
let caught2 = false
try {
    col.sort_by([1, 2], fn(x) { throw "boom2" })
} catch e {
    caught2 = true
}
say caught2
)DRN",
            "\"\\/\b\f\n\r\tA\xce\xb1\xe2\x82\xac\n[null,null]\ntrue\ntrue\n");
    requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j\nj.parse(\"{\\\"a\\\" 1}\")\n"); }, "json missing colon");
    requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j\nj.parse(\"{\\\"a\\\":1 2}\")\n"); }, "json missing comma");
    requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j\nj.parse(\"\\\"unclosed\")\n"); }, "json unclosed string");
    requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j\nj.parse(\"\\\"\\\\x\\\"\")\n"); }, "json invalid escape");
    requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j\nj.parse(\"\\\"\\\\u123\\\"\")\n"); }, "json short unicode");
    requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j\nj.parse(\"\\\"\\\\uZZZZ\\\"\")\n"); }, "json bad unicode hex");
    requireThrows<DragonError>([&]() { runCode("import \"std/json\" as j\nj.parse(\"-\")\n"); }, "json bad number");
    requireThrows<DragonError>([&]() { runCode("import \"std/math\" as m\nm.round(m.exp(1000))\n"); }, "math.round Inf");
}

TEST_CASE(phase5_m2_net_http_fs_system_process) {
    auto run3WayCfg = [](const std::string& code, const std::string& expected, const RuntimeConfig& cfg) {
        std::string treeOut = runCode(code, cfg);
        require(treeOut == expected, "tree-walk output mismatch:\nGOT:\n" + treeOut + "\nEXPECTED:\n" + expected);
        for (OptimizationLevel lvl : {OptimizationLevel::O0, OptimizationLevel::O1}) {
            auto prog = parse(tokenize(code, "<p5m2.drn>"));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler comp(lvl);
            DragonVM vm(cfg);
            vm.setOptimizationLevel(lvl);
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            vm.execute(comp.compile(prog, "<p5m2.drn>"));
            std::cout.rdbuf(oldBuf);
            require(oss.str() == expected, "VM parity mismatch for Phase 5 M2");
        }
    };

    // 1. Deny-by-default permissions across all 3 engines
    for (const char* deniedSrc : {
             "import \"std/net\" as net\nnet.connect(\"127.0.0.1\", 80)\n",
             "import \"std/net\" as net\nnet.resolve(\"localhost\")\n",
             "import \"std/http\" as http\nhttp.get(\"http://127.0.0.1:8080/\")\n",
             "import \"std/system\" as sys\nsys.env(\"PATH\")\n",
             "import \"std/system\" as sys\nsys.env_keys()\n",
             "import \"std/process\" as proc\nproc.run(\"/bin/echo\", [\"hi\"])\n",
         }) {
        requireThrows<DragonError>([&]() { runCode(deniedSrc); }, "deny-by-default tree");
        requireThrows<DragonError>([&]() {
            auto prog = parse(tokenize(deniedSrc, "<deny.drn>"));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler comp(OptimizationLevel::O0);
            DragonVM vm;
            vm.execute(comp.compile(prog, "<deny.drn>"));
        }, "deny-by-default VM -O0");
        requireThrows<DragonError>([&]() {
            auto prog = parse(tokenize(deniedSrc, "<deny.drn>"));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler comp(OptimizationLevel::O1);
            DragonVM vm;
            vm.setOptimizationLevel(OptimizationLevel::O1);
            vm.execute(comp.compile(prog, "<deny.drn>"));
        }, "deny-by-default VM -O1");
    }

    // 2. std/net loopback TCP, binary + UTF-8, timeout, idempotent close
    {
        RuntimeConfig netCfg;
        netCfg.permissions.allowNet = true;
        netCfg.permissions.netAllowHosts = {"127.0.0.1"};
        run3WayCfg(R"DRN(
import "std/net" as net
let srv = net.listen("127.0.0.1", 0)
let port = net.listener_port(srv)
let cli = net.connect("127.0.0.1", port, 2000)
let acc = net.accept(srv, 2000)
net.set_timeout(cli, 2000)
net.set_timeout(acc, 2000)
say net.send(cli, "hello-tcp")
say net.recv_text(acc, 64, 2000)
say net.send(acc, [65, 66, 67])
say net.recv(cli, 64, 2000)
say net.close(cli)
say net.close(cli)
say net.close(acc)
say net.close(srv)
let ips = net.resolve("127.0.0.1")
say len(ips) >= 1
)DRN",
                   "9\nhello-tcp\n3\n[65, 66, 67]\ntrue\nfalse\ntrue\ntrue\ntrue\n",
                   netCfg);

        requireThrows<DragonError>([&]() { runCode("import \"std/net\" as net\nnet.connect(\"localhost\", 80)\n", netCfg); },
                                   "net host allowlist enforced");
        requireThrows<DragonError>([&]() { runCode("import \"std/net\" as net\nnet.connect(\"127.0.0.1\", 0)\n", netCfg); },
                                   "net invalid port 0");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/net\" as net\nlet s = net.listen(\"127.0.0.1\", 0)\nnet.close(s)\nnet.listener_port(s)\n", netCfg);
        }, "net closed handle rejected");
    }

    // 3. std/http local loopback server fixture (GET, POST, PUT, PATCH, DELETE, HEAD, redirect, max_bytes, invalid URLs)
    {
#ifdef _WIN32
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        SOCKET srvFd = ::socket(AF_INET, SOCK_STREAM, 0);
#else
        int srvFd = ::socket(AF_INET, SOCK_STREAM, 0);
#endif
        int one = 1;
        setsockopt(srvFd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        require(::bind(srvFd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0, "http test bind");
        require(::listen(srvFd, 16) == 0, "http test listen");
        struct sockaddr_in bound{};
        socklen_t blen = sizeof(bound);
        require(getsockname(srvFd, reinterpret_cast<struct sockaddr*>(&bound), &blen) == 0, "http test getsockname");
        int httpPort = ntohs(bound.sin_port);

        std::atomic<bool> stopSrv{false};
        std::thread srvThread([&]() {
            while (!stopSrv.load()) {
                fd_set rfds;
                FD_ZERO(&rfds);
                FD_SET(srvFd, &rfds);
                struct timeval tv{0, 50000};
                int rc = select(static_cast<int>(srvFd + 1), &rfds, nullptr, nullptr, &tv);
                if (rc <= 0) continue;
                auto cli = ::accept(srvFd, nullptr, nullptr);
                if (cli < 0) continue;
                char buf[4096];
                int n = ::recv(cli, buf, sizeof(buf) - 1, 0);
                if (n > 0) {
                    buf[n] = '\0';
                    std::string req(buf, static_cast<size_t>(n));
                    std::string resp;
                    if (req.find("GET /redir-bad") == 0) {
                        resp = "HTTP/1.1 302 Found\r\nLocation: http://example.com/nope\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                    } else if (req.find("GET /redir") == 0) {
                        resp = "HTTP/1.1 302 Found\r\nLocation: /ok\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                    } else if (req.find("GET /big") == 0) {
                        std::string big(2048, 'Z');
                        resp = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(big.size()) + "\r\nConnection: close\r\n\r\n" + big;
                    } else if (req.find("HEAD /") == 0) {
                        resp = "HTTP/1.1 204 No Content\r\nX-Dragon: test\r\nConnection: close\r\n\r\n";
                    } else if (req.find("POST ") == 0 || req.find("PUT ") == 0 || req.find("PATCH ") == 0 || req.find("DELETE ") == 0) {
                        std::string m = req.substr(0, req.find(' '));
                        resp = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(m.size()) + "\r\nConnection: close\r\n\r\n" + m;
                    } else {
                        resp = "HTTP/1.1 200 OK\r\nX-Test: ok\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello";
                    }
                    ::send(cli, resp.data(), static_cast<int>(resp.size()), 0);
                }
#ifdef _WIN32
                closesocket(cli);
#else
                ::close(cli);
#endif
            }
        });

        RuntimeConfig httpCfg;
        httpCfg.permissions.allowHttp = true;
        httpCfg.permissions.httpAllowHosts = {"127.0.0.1"};
        std::string base = "http://127.0.0.1:" + std::to_string(httpPort);
        run3WayCfg(
            "import \"std/http\" as http\n"
            "let r1 = http.get(\"" + base + "/ok\", {\"headers\": {\"X-Custom\": \"1\"}})\n"
            "say r1[\"status\"]\nsay r1[\"body\"]\nsay r1[\"headers\"][\"x-test\"]\n"
            "let r2 = http.get(\"" + base + "/redir\")\n"
            "say r2[\"status\"]\nsay r2[\"body\"]\n"
            "say http.post(\"" + base + "/p\", \"abc\")[\"body\"]\n"
            "say http.put(\"" + base + "/p\", [1, 2])[\"body\"]\n"
            "say http.patch(\"" + base + "/p\", \"x\")[\"body\"]\n"
            "say http.delete(\"" + base + "/p\")[\"body\"]\n"
            "say http.head(\"" + base + "/h\")[\"status\"]\n",
            "200\nhello\nok\n200\nhello\nPOST\nPUT\nPATCH\nDELETE\n204\n",
            httpCfg);

        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"" + base + "/big\", {\"max_bytes\": 100})\n", httpCfg);
        }, "http max_bytes enforced");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"" + base + "/redir-bad\")\n", httpCfg);
        }, "http redirect host allowlist enforced");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"file:///etc/passwd\")\n", httpCfg);
        }, "http file:// rejected");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"" + base + "/ok\", {\"headers\": {\"Bad\\r\\n\": \"1\"}})\n", httpCfg);
        }, "http CRLF header rejected");

        stopSrv.store(true);
        srvThread.join();
#ifdef _WIN32
        closesocket(srvFd);
#else
        ::close(srvFd);
#endif
    }

    // 4. std/fs & std/path expansions + sandbox + read-only / deny-fs
    {
        namespace fs = std::filesystem;
        fs::path tmpDir = fs::temp_directory_path() / "dragon_p5m2_fs_test";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir);

        RuntimeConfig fsCfg;
        fsCfg.sandboxRoot = tmpDir.string();
        std::string f1 = (tmpDir / "a.bin").string();
        std::string f2 = (tmpDir / "b.bin").string();
        std::string sub = (tmpDir / "sub").string();
        run3WayCfg(
            "import \"std/fs\" as fs\n"
            "import \"std/path\" as p\n"
            "say p.normalize(\"a/b/../c\")\n"
            "say p.stem(\"/tmp/file.tar.gz\")\n"
            "say p.is_abs(\"rel/path\")\n"
            "fs.mkdir(\"" + sub + "\")\n"
            "fs.write_bytes(\"" + f1 + "\", [0, 1, 255])\n"
            "say fs.read_bytes(\"" + f1 + "\")\n"
            "fs.write_atomic(\"" + f1 + "\", [10, 20])\n"
            "say fs.read_bytes(\"" + f1 + "\")\n"
            "fs.copy(\"" + f1 + "\", \"" + f2 + "\")\n"
            "let st = fs.stat(\"" + f2 + "\")\n"
            "say st[\"size\"]\nsay st[\"is_file\"]\n"
            "say len(fs.list_dir(\"" + tmpDir.string() + "\")) >= 2\n"
            "fs.remove(\"" + f1 + "\")\n"
            "fs.remove(\"" + f2 + "\")\n"
            "fs.remove_dir(\"" + sub + "\")\n",
            "a/c\nfile.tar\nfalse\n[0, 1, 255]\n[10, 20]\n2\ntrue\ntrue\n",
            fsCfg);

        RuntimeConfig roCfg = fsCfg;
        roCfg.permissions.allowFsWrite = false;
        requireThrows<DragonError>([&]() {
            runCode("import \"std/fs\" as fs\nfs.write_text(\"" + f1 + "\", \"x\")\n", roCfg);
        }, "fs read-only mode denies write");

        RuntimeConfig denyFsCfg = fsCfg;
        denyFsCfg.permissions.allowFsRead = false;
        denyFsCfg.permissions.allowFsWrite = false;
        requireThrows<DragonError>([&]() {
            runCode("import \"std/fs\" as fs\nfs.exists(\"" + f1 + "\")\n", denyFsCfg);
        }, "fs deny-fs denies exists");

        fs::remove_all(tmpDir, ec);
    }

    // 5. std/system & std/process
    {
        RuntimeConfig sysCfg;
        sysCfg.permissions.allowEnv = true;
        sysCfg.permissions.allowProcess = true;
        run3WayCfg(R"DRN(
import "std/system" as sys
say len(sys.os()) > 0
say len(sys.arch()) > 0
say sys.version() == "0.4.0"
say sys.cpu_count() >= 1
say len(sys.cwd()) > 0
say sys.monotonic_ms() >= 0
say sys.monotonic_ns() >= 0
sys.sleep_ms(1)
say len(sys.env_keys()) >= 0
)DRN",
                   "true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\n",
                   sysCfg);

#ifndef _WIN32
        sysCfg.permissions.processAllowlist = {"/bin/echo", "/bin/sleep"};
        run3WayCfg(R"DRN(
import "std/process" as proc
let r = proc.run("/bin/echo", ["hello;world"], {"timeout_ms": 2000})
say r["status"]
say r["stdout"]
say r["timed_out"]
let t = proc.run("/bin/sleep", ["5"], {"timeout_ms": 50})
say t["timed_out"]
)DRN",
                   "0\nhello;world\n\nfalse\ntrue\n",
                   sysCfg);
        requireThrows<DragonError>([&]() {
            runCode("import \"std/process\" as proc\nproc.run(\"/bin/ls\", [])\n", sysCfg);
        }, "process allowlist enforced");
#endif
    }
}

TEST_CASE(phase5_m3_concurrency_task_and_channel) {
    auto run3WayCfg = [](const std::string& code, const std::string& expected, const RuntimeConfig& cfg) {
        std::string treeOut = runCode(code, cfg);
        require(treeOut == expected, "tree-walk output mismatch:\nGOT:\n" + treeOut + "\nEXPECTED:\n" + expected);
        for (OptimizationLevel lvl : {OptimizationLevel::O0, OptimizationLevel::O1}) {
            auto prog = parse(tokenize(code, "<p5m3.drn>"));
            SemanticAnalyzer sem;
            sem.analyze(prog);
            BytecodeCompiler comp(lvl);
            DragonVM vm(cfg);
            vm.setOptimizationLevel(lvl);
            std::ostringstream oss;
            auto* oldBuf = std::cout.rdbuf(oss.rdbuf());
            vm.execute(comp.compile(prog, "<p5m3.drn>"));
            std::cout.rdbuf(oldBuf);
            require(oss.str() == expected, "VM parity mismatch for Phase 5 M3");
        }
    };

    namespace fs = std::filesystem;
    fs::path tmpDir = fs::temp_directory_path() / "dragon_p5m3_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir);

    fs::path workerMod = tmpDir / "worker.drn";
    {
        std::ofstream wf(workerMod);
        wf << R"DRN(
import "std/channel" as ch
import "std/task" as task
import "std/system" as sys
import "std/math" as m

export def compute_gcd(a, b) {
    return m.gcd(a, b)
}

export def mutate_arg(xs) {
    push(xs, 999)
    return xs
}

export def fail_task() {
    throw "worker-boom"
}

export def spin_until_cancelled() {
    let i = 0
    while true {
        if task.is_cancelled() {
            return i
        }
        i = i + 1
    }
}

export def wait_channel(c) {
    return ch.receive(c, 5000)
}

export def send_batch(c, start, count) {
    for i in range(start, start + count) {
        ch.send(c, i, 5000)
    }
    return count
}

export def nested_spawn_attempt() {
    return task.spawn("std/math::gcd", [4, 6])
}

export def read_env_attempt() {
    return sys.env("PATH")
}
)DRN";
    }

    RuntimeConfig cfg;
    cfg.sandboxRoot = tmpDir.string();
    std::string wPath = workerMod.string();

    // 1. Task spawn, await, await_all, status, mutation isolation, and stdlib entry
    run3WayCfg(
        "import \"std/task\" as task\n"
        "let t1 = task.spawn(\"std/math::gcd\", [48, 18])\n"
        "let t2 = task.spawn(\"" + wPath + "::compute_gcd\", [100, 25])\n"
        "let res = task.await_all([t1, t2], 5000)\n"
        "say res\n"
        "say task.status(t1)\n"
        "let orig = [1, 2]\n"
        "let t3 = task.spawn(\"" + wPath + "::mutate_arg\", [orig])\n"
        "let out = task.await(t3, 5000)\n"
        "say orig\n"
        "say out\n",
        "[6, 25]\ncompleted\n[1, 2]\n[1, 2, 999]\n",
        cfg);

    // 2. Channels: FIFO, try_send/try_receive, closed draining, wakeups
    run3WayCfg(
        "import \"std/channel\" as ch\n"
        "import \"std/task\" as task\n"
        "let c = ch.create(2)\n"
        "say ch.try_send(c, 10)\n"
        "say ch.try_send(c, 20)\n"
        "say ch.try_send(c, 30)\n"
        "say ch.try_receive(c)[\"value\"]\n"
        "ch.close(c)\n"
        "say ch.is_closed(c)\n"
        "say ch.receive(c)\n"
        "say ch.try_receive(c)[\"closed\"]\n"
        "let c2 = ch.create(8)\n"
        "let t = task.spawn(\"" + wPath + "::send_batch\", [c2, 1, 5])\n"
        "let sum = 0\n"
        "for i in range(5) {\n"
        "    sum = sum + ch.receive(c2, 5000)\n"
        "}\n"
        "say task.await(t, 5000)\n"
        "say sum\n",
        "true\ntrue\nfalse\n10\ntrue\n20\ntrue\n5\n15\n",
        cfg);

    // 3. Cooperative cancellation (running task + channel-blocked task) & timeout non-cancellation
    run3WayCfg(
        "import \"std/task\" as task\n"
        "import \"std/channel\" as ch\n"
        "let t = task.spawn(\"" + wPath + "::spin_until_cancelled\", [])\n"
        "let ok = task.cancel(t)\n"
        "say ok\n"
        "let c = ch.create(1)\n"
        "let tb = task.spawn(\"" + wPath + "::wait_channel\", [c])\n"
        "task.cancel(tb)\n"
        "let caught = false\n"
        "try {\n"
        "    task.await(tb, 5000)\n"
        "} catch e {\n"
        "    caught = true\n"
        "}\n"
        "say caught\n"
        "say task.status(tb)\n",
        "true\ntrue\ncancelled\n",
        cfg);

    // 4. Failure propagation, nested task restriction, permission inheritance, invalid transfers
    requireThrows<DragonError>([&]() {
        runCode("import \"std/task\" as task\nlet t = task.spawn(\"" + wPath + "::fail_task\", [])\ntask.await(t, 5000)\n", cfg);
    }, "task failure propagates");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/task\" as task\nlet t = task.spawn(\"" + wPath + "::nested_spawn_attempt\", [])\ntask.await(t, 5000)\n", cfg);
    }, "nested task spawn restricted");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/task\" as task\nlet t = task.spawn(\"" + wPath + "::read_env_attempt\", [])\ntask.await(t, 5000)\n", cfg);
    }, "worker inherits denied env permission");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/task\" as task\ntask.spawn(fn(x) { return x }, [1])\n", cfg);
    }, "closure rejected in task.spawn");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/task\" as task\nlet a = []\npush(a, a)\ntask.spawn(\"std/math::gcd\", [a])\n", cfg);
    }, "cyclic list rejected in task.spawn");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/channel\" as ch\nlet c = ch.create(1)\nch.close(c)\nch.send(c, 1)\n", cfg);
    }, "send on closed channel throws");
    requireThrows<DragonError>([&]() {
        runCode("import \"std/channel\" as ch\nlet c = ch.create(1)\nch.close(c)\nch.receive(c)\n", cfg);
    }, "receive on closed empty channel throws");

    // 5. Await timeout must NOT cancel the task
    run3WayCfg(
        "import \"std/task\" as task\n"
        "import \"std/channel\" as ch\n"
        "let c = ch.create(1)\n"
        "let t = task.spawn(\"" + wPath + "::wait_channel\", [c])\n"
        "let timedOut = false\n"
        "try {\n"
        "    task.await(t, 20)\n"
        "} catch e {\n"
        "    timedOut = true\n"
        "}\n"
        "say timedOut\n"
        "say task.status(t) != \"cancelled\"\n"
        "ch.send(c, 77, 2000)\n"
        "say task.await(t, 5000)\n",
        "true\ntrue\n77\n",
        cfg);

    // 6. Bounded stress test: 40 concurrent tasks & channel fan-in
    run3WayCfg(
        "import \"std/task\" as task\n"
        "let ids = []\n"
        "for i in range(40) {\n"
        "    push(ids, task.spawn(\"std/math::gcd\", [12 + i * 6, 18]))\n"
        "}\n"
        "let res = task.await_all(ids, 10000)\n"
        "say len(res)\n",
        "40\n",
        cfg);

    fs::remove_all(tmpDir, ec);
}

TEST_CASE(phase5_m4_acceptance_and_coverage) {
    // 1. Concurrency transfer types, aggregate 32 MiB limit, task pruning, timeouts, and error paths
    {
        RuntimeConfig cfg;
        // Transferable map with null, int, bool, string keys & float values
        runCode(R"DRN(
import "std/task" as task
import "std/channel" as ch
let c = ch.create(4)
let m = {null: 1, true: 2.5, 42: "ok", "nested": [1, false, null]}
ch.send(c, m, 1000)
let got = ch.receive(c, 1000)
if got[42] != "ok" { throw "bad map transfer" }
ch.close(c)
)DRN",
                cfg);

        // Task pruning: spawn & await > 256 tasks sequentially without hitting 256-task quota!
        runCode(R"DRN(
import "std/task" as task
for i in range(270) {
    let t = task.spawn("std/math::gcd", [12, 18])
    task.await(t, 5000)
}
)DRN",
                cfg);

        // Invalid transferable values & limits
        requireThrows<DragonError>([&]() {
            runCode("import \"std/channel\" as ch\nlet c = ch.create(1)\nlet m = {}\nm[\"self\"] = m\nch.send(c, m)\n", cfg);
        }, "cyclic map rejected in channel.send");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/channel\" as ch\nlet c = ch.create(1)\nch.send(c, fn(x) { return x })\n", cfg);
        }, "function rejected in channel.send");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/channel\" as ch\nch.create(0)\n", cfg);
        }, "channel.create(0) rejected");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/channel\" as ch\nlet c = ch.create(1)\nch.receive(c, 10)\n", cfg);
        }, "channel.receive timeout");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/channel\" as ch\nlet c = ch.create(1)\nch.send(c, 1)\nch.send(c, 2, 10)\n", cfg);
        }, "channel.send timeout on full channel");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/task\" as task\ntask.spawn(\"bad_entry\", [])\n", cfg);
        }, "task.spawn bad entry format");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/task\" as task\nlet t = task.spawn(\"std/math::nonexistent\", [])\ntask.await(t, 5000)\n", cfg);
        }, "task.spawn nonexistent export");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/task\" as task\nlet t = task.spawn(\"std/math::gcd\", [1])\ntask.await(t, 5000)\n", cfg);
        }, "task.spawn arity mismatch");

        // Aggregate 32 MiB buffered memory limit across channels
        requireThrows<DragonError>([&]() {
            runCode(R"DRN(
import "std/channel" as ch
import "std/strings" as s
let big = s.repeat("A", 1048576)
let c = ch.create(64)
for i in range(40) {
    ch.send(c, big, 1000)
}
)DRN",
                    cfg);
        }, "aggregate 32 MiB channel buffer limit enforced");
    }

    // 2. M2 HTTP, Net, FS, Path, System, Process error & TLS negative paths
    {
        RuntimeConfig httpCfg;
        httpCfg.permissions.allowHttp = true;
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.request(\"TRACE\", \"http://127.0.0.1/\")\n", httpCfg);
        }, "http unsupported method TRACE");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"http://user:pass@127.0.0.1/\")\n", httpCfg);
        }, "http embedded userinfo rejected");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"http://127.0.0.1:99999/\")\n", httpCfg);
        }, "http port out of range");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"http://[::1]:80/\", {\"max_redirects\": 99})\n", httpCfg);
        }, "http invalid max_redirects");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"http://127.0.0.1/\", {\"timeout_ms\": 0})\n", httpCfg);
        }, "http invalid timeout_ms");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/http\" as http\nhttp.get(\"http://127.0.0.1/\", {\"max_bytes\": 0})\n", httpCfg);
        }, "http invalid max_bytes");

        // HTTPS certificate/handshake verification negative test against plain TCP listener
        RuntimeConfig tlsCfg;
        tlsCfg.permissions.allowNet = true;
        tlsCfg.permissions.allowHttp = true;
        requireThrows<DragonError>([&]() {
            runCode(R"DRN(
import "std/net" as net
import "std/http" as http
let srv = net.listen("127.0.0.1", 0)
let p = net.listener_port(srv)
http.get("https://127.0.0.1:" + str(p) + "/", {"timeout_ms": 500})
)DRN",
                    tlsCfg);
        }, "https rejects non-TLS / unverified endpoint");

        RuntimeConfig netCfg;
        netCfg.permissions.allowNet = true;
        requireThrows<DragonError>([&]() {
            runCode("import \"std/net\" as net\nnet.listen(\"127.0.0.1\", 0, 999)\n", netCfg);
        }, "net invalid backlog");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/net\" as net\nnet.recv(9999, 64)\n", netCfg);
        }, "net invalid handle");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/net\" as net\nlet s = net.listen(\"127.0.0.1\", 0)\nnet.accept(s, 10)\n", netCfg);
        }, "net.accept timeout");
        requireThrows<DragonError>([&]() {
            runCode("import \"std/system\" as sys\nsys.sleep_ms(-1)\n", netCfg);
        }, "system.sleep_ms negative");
    }

    // 3. FS temp_file, temp_dir, rename, remove_dir, path.resolve, path.relative
    {
        namespace fs = std::filesystem;
        fs::path tmpDir = fs::temp_directory_path() / "dragon_p5m4_fs";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir);
        RuntimeConfig fsCfg;
        fsCfg.sandboxRoot = tmpDir.string();
        runCode(
            "import \"std/fs\" as fs\n"
            "import \"std/path\" as p\n"
            "let d = fs.temp_dir(\"p5m4_\")\n"
            "let f = fs.temp_file(\"f_\")\n"
            "let f2 = p.join(d, \"moved.txt\")\n"
            "fs.write_text(f, \"hi\")\n"
            "fs.rename(f, f2)\n"
            "if !fs.is_dir(d) || fs.is_symlink(f2) { throw \"bad fs flags\" }\n"
            "let rel = p.relative(f2, d)\n"
            "if rel != \"moved.txt\" { throw \"bad relative\" }\n"
            "let res = p.resolve(f2)\n"
            "if len(res) == 0 { throw \"bad resolve\" }\n"
            "fs.remove(f2)\n"
            "fs.remove_dir(d)\n",
            fsCfg);
        fs::remove_all(tmpDir, ec);
    }

    // 4. Permitted child-process execution from inside a std/task worker (fork+execve thread-safety)
#ifndef _WIN32
    {
        namespace fs = std::filesystem;
        fs::path tmpDir = fs::temp_directory_path() / "dragon_p5m4_proc";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir);
        fs::path wMod = tmpDir / "proc_worker.drn";
        {
            std::ofstream wf(wMod);
            wf << "import \"std/process\" as proc\n"
                  "export def run_echo(msg) {\n"
                  "    return proc.run(\"/bin/echo\", [msg], {\"env\": {\"LANG\": \"C\"}, \"timeout_ms\": 2000})[\"stdout\"]\n"
                  "}\n";
        }
        RuntimeConfig pCfg;
        pCfg.sandboxRoot = tmpDir.string();
        pCfg.permissions.allowProcess = true;
        pCfg.permissions.processAllowlist = {"/bin/echo"};
        std::string out = runCode(
            "import \"std/task\" as task\n"
            "let ids = []\n"
            "for i in range(4) {\n"
            "    push(ids, task.spawn(\"" + wMod.string() + "::run_echo\", [\"ok-\" + str(i)]))\n"
            "}\n"
            "let res = task.await_all(ids, 5000)\n"
            "say len(res)\n",
            pCfg);
        require(out == "4\n", "concurrent process.run from workers");
        fs::remove_all(tmpDir, ec);
    }
#endif
}

TEST_CASE(phase6_m1_advanced_lsp) {
    // 1. UTF-8 / UTF-16 position conversion (ASCII, 3-byte BMP, 4-byte non-BMP emoji, CRLF)
    {
        const std::string line = "let s = \"😀aé\"";
        // '😀' is at byte 9..13 (4 UTF-8 bytes, 2 UTF-16 code units)
        require(lsp::utf8ColToUtf16(line, 9) == 9, "utf8->utf16 before emoji");
        require(lsp::utf8ColToUtf16(line, 13) == 11, "utf8->utf16 after emoji");
        require(lsp::utf16ColToUtf8(line, 11) == 13, "utf16->utf8 after emoji");
        require(lsp::utf8ColToUtf16(line, 14) == 12, "utf8->utf16 after 'a'");
        require(lsp::utf8ColToUtf16(line, 16) == 13, "utf8->utf16 after 'é'");

        lsp::LineIndex idx;
        idx.build("let a = \"😀\"\r\nlet b = 2\r\n");
        require(idx.lineCount() == 3, "CRLF line count");
        auto pos = idx.offsetToPos(idx.lineStarts[1] + 4, lsp::PositionEncoding::Utf16);
        require(pos.line == 1 && pos.character == 4, "CRLF line 1 offset");
    }

    // 2. Standard library metadata completeness (all 21 modules)
    {
        const auto& mods = allStdlibModuleMetadata();
        require(mods.size() == 21, "stdlib metadata covers all 21 modules");
        require(findStdlibModuleMetadata("std/math") != nullptr, "std/math metadata");
        require(findStdlibModuleMetadata("std/task") != nullptr, "std/task metadata");
        require(findStdlibModuleMetadata("std/channel") != nullptr, "std/channel metadata");
        require(findStdlibFunctionMetadata("std/json", "parse") != nullptr, "std/json.parse metadata");
        require(findStdlibFunctionMetadata("std/http", "get") != nullptr, "std/http.get metadata");
    }

    // 3. Full LSP lifecycle, encoding negotiation, cancellation, error codes, didChange/didClose
    {
        DragonLspServer srv;
        std::ostringstream out;

        std::string initResp = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{"
            "\"capabilities\":{\"general\":{\"positionEncodings\":[\"utf-8\",\"utf-16\"]},"
            "\"textDocument\":{\"completion\":{\"completionItem\":{\"snippetSupport\":true}}}}}}",
            out);
        require(initResp.find("\"positionEncoding\":\"utf-8\"") != std::string::npos, "negotiated utf-8");
        require(initResp.find("\"semanticTokensProvider\"") != std::string::npos, "semanticTokensProvider");
        require(initResp.find("\"signatureHelpProvider\"") != std::string::npos, "signatureHelpProvider");
        require(initResp.find("\"renameProvider\"") != std::string::npos, "renameProvider");

        srv.handleMessage("{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}", out);

        // Cancel request
        srv.handleMessage("{\"jsonrpc\":\"2.0\",\"method\":\"$/cancelRequest\",\"params\":{\"id\":99}}", out);
        std::string cancelResp = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":99,\"method\":\"textDocument/hover\",\"params\":{\"textDocument\":{\"uri\":\"file:///x.drn\"},\"position\":{\"line\":0,\"character\":0}}}",
            out);
        require(cancelResp.find("-32800") != std::string::npos, "cancelled request returns -32800");

        // Malformed JSON / invalid request / unknown method / oversized body
        std::string parseErr = srv.handleMessage("{not valid json", out);
        require(parseErr.find("-32700") != std::string::npos, "parse error -32700");
        std::string invReq = srv.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":2}", out);
        require(invReq.find("-32600") != std::string::npos, "invalid request -32600");
        std::string unkMeth = srv.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"nope/foo\"}", out);
        require(unkMeth.find("-32601") != std::string::npos, "unknown method -32601");
        std::string huge(DragonLspServer::kMaxMessageBytes + 16, ' ');
        std::string hugeResp = srv.handleMessage(huge, out);
        require(hugeResp.find("-32600") != std::string::npos, "oversized message rejected");

        // didOpen, incremental didChange, stale version ignored, didClose clears diagnostics
        std::ostringstream diagStream;
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
            "\"uri\":\"file:///inc.drn\",\"version\":2,\"text\":\"let alpha = 10\\n\"}}}",
            diagStream);
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///inc.drn\",\"version\":1},"
            "\"contentChanges\":[{\"text\":\"broken =\"}]}}",
            diagStream);
        require(diagStream.str().find("syntax-error") == std::string::npos, "stale version ignored");

        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///inc.drn\",\"version\":3},"
            "\"contentChanges\":[{\"range\":{\"start\":{\"line\":0,\"character\":12},\"end\":{\"line\":0,\"character\":14}},\"text\":\"42\"}]}}",
            diagStream);

        std::ostringstream closeStream;
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didClose\",\"params\":{\"textDocument\":{\"uri\":\"file:///inc.drn\"}}}",
            closeStream);
        require(closeStream.str().find("\"diagnostics\":[]") != std::string::npos, "didClose clears diagnostics");
    }

    // 4. Scope-aware completion, hover, signatureHelp, definition, references (shadowing), semanticTokens, rename, codeAction
    {
        namespace fs = std::filesystem;
        fs::path tmpDir = fs::temp_directory_path() / "dragon_p6m1_lsp_ws";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir);

        fs::path helperPath = tmpDir / "helper.drn";
        {
            std::ofstream hf(helperPath);
            hf << "export def compute(a, b) {\n"
                  "    return a + b\n"
                  "}\n";
        }
        fs::path mainPath = tmpDir / "main.drn";
        const std::string mainSrc =
            "import \"std/math\" as m\n"
            "import \"./helper.drn\" as h\n"
            "struct Point { x, y }\n"
            "let val = 10\n"
            "def addOne(val) {\n"
            "    let p = Point(1, 2)\n"
            "    return val + p.x\n"
            "}\n"
            "let res = m.pow(2, 3) + h.compute(val, 5)\n";
        {
            std::ofstream mf(mainPath);
            mf << mainSrc;
        }

        DragonLspServer srv;
        std::ostringstream out;
        std::string rootUri = lsp::pathToUri(tmpDir.string());
        std::string mainUri = lsp::pathToUri(mainPath.string());
        std::string helperUri = lsp::pathToUri(helperPath.string());

        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{"
            "\"rootUri\":\"" + rootUri + "\","
            "\"capabilities\":{\"textDocument\":{\"completion\":{\"completionItem\":{\"snippetSupport\":true}}}}}}",
            out);
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
            "\"uri\":\"" + mainUri + "\",\"version\":1,\"text\":\"" +
            [&]() {
                std::string esc;
                for (char c : mainSrc) {
                    if (c == '"') esc += "\\\"";
                    else if (c == '\n') esc += "\\n";
                    else esc += c;
                }
                return esc;
            }() + "\"}}}",
            out);

        // Hover on m.pow (line 8, char 12)
        std::string hov = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/hover\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":8,\"character\":12}}}",
            out);
        require(hov.find("pow(base, exp)") != std::string::npos && hov.find("std/math") != std::string::npos,
                "hover shows stdlib math.pow doc");

        // Signature help inside m.pow(2, 3) (line 8, char 19 -> second arg)
        std::string sig = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/signatureHelp\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":8,\"character\":19}}}",
            out);
        require(sig.find("pow(base, exp)") != std::string::npos && sig.find("\"activeParameter\":1") != std::string::npos,
                "signatureHelp detects activeParameter 1");

        // Cross-file definition on h.compute (line 8, char 27)
        std::string def = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/definition\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":8,\"character\":27}}}",
            out);
        require(def.find(helperUri) != std::string::npos, "cross-file definition navigates to helper.drn");

        // References on outer `val` (line 3, char 5) must NOT include inner param `val` (line 4/6)
        std::string refs = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"textDocument/references\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":3,\"character\":5},"
            "\"context\":{\"includeDeclaration\":true}}}",
            out);
        require(refs.find("\"line\":3") != std::string::npos, "refs includes outer decl");
        require(refs.find("\"line\":8") != std::string::npos, "refs includes outer use");
        require(refs.find("\"line\":6") == std::string::npos, "refs excludes shadowed param");

        // Rename outer `val` -> `total` (only lines 3 and 8)
        std::string ren = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"textDocument/rename\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":3,\"character\":5},"
            "\"newName\":\"total\"}}",
            out);
        require(ren.find("\"newText\":\"total\"") != std::string::npos, "rename produces edits");
        require(ren.find("\"line\":6") == std::string::npos, "rename preserves lexical identity");

        // Rename conflict (`res` already in scope 0)
        std::string renConflict = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"textDocument/rename\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":3,\"character\":5},"
            "\"newName\":\"res\"}}",
            out);
        require(renConflict.find("\"error\"") != std::string::npos, "rename detects conflict");

        // Semantic tokens & workspace symbols
        std::string semTok = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"textDocument/semanticTokens/full\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"}}}",
            out);
        require(semTok.find("\"data\":[") != std::string::npos, "semanticTokens returns data");

        std::string wsSym = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"workspace/symbol\",\"params\":{\"query\":\"comp\"}}",
            out);
        require(wsSym.find("compute") != std::string::npos, "workspace/symbol finds helper.drn symbol");

        // Completion on `m.`
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
            "\"uri\":\"file:///comp.drn\",\"version\":1,\"text\":\"import \\\"std/math\\\" as m\\nm.\"}}} ",
            out);
        std::string comp = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"textDocument/completion\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///comp.drn\"},\"position\":{\"line\":1,\"character\":2}}}",
            out);
        require(comp.find("\"label\":\"sqrt\"") != std::string::npos, "completion on m. returns std/math exports");

        // Code action on unknown stdlib typo `std/ma`
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
            "\"uri\":\"file:///fix.drn\",\"version\":1,\"text\":\"import \\\"std/ma\\\" as m\\n\"}}}",
            out);
        std::string acts = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"textDocument/codeAction\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///fix.drn\"},\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":16}}}}",
            out);
        require(acts.find("std/math") != std::string::npos, "codeAction suggests std/math");

        // Security negative test: analyzing side-effecting Dragon code NEVER executes it
        fs::path sideEffectFile = tmpDir / "should_not_exist.txt";
        std::string evilCode =
            "import \"std/fs\" as fs\n"
            "import \"std/process\" as proc\n"
            "import \"std/http\" as http\n"
            "fs.writeFile(\"" + sideEffectFile.string() + "\", \"pwned\")\n"
            "proc.run(\"/bin/echo\", [\"pwned\"])\n"
            "http.get(\"http://127.0.0.1:9999/\")\n";
        std::ostringstream evilOut;
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{"
            "\"uri\":\"" + lsp::pathToUri((tmpDir / "evil.drn").string()) + "\",\"version\":1,\"text\":\"" +
            [&]() {
                std::string esc;
                for (char c : evilCode) {
                    if (c == '"') esc += "\\\"";
                    else if (c == '\n') esc += "\\n";
                    else esc += c;
                }
                return esc;
            }() + "\"}}}",
            evilOut);
        require(!fs::exists(sideEffectFile, ec), "LSP analysis must never execute Dragon code");

        // Document highlight, prepareRename, watched files, config change, JSON depth/escape edge cases
        std::string hl = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"textDocument/documentHighlight\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":3,\"character\":5}}}",
            out);
        require(hl.find("\"range\"") != std::string::npos, "documentHighlight returns ranges");

        std::string prepOk = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"textDocument/prepareRename\",\"params\":{"
            "\"textDocument\":{\"uri\":\"" + mainUri + "\"},\"position\":{\"line\":3,\"character\":5}}}",
            out);
        require(prepOk.find("\"placeholder\":\"val\"") != std::string::npos, "prepareRename returns placeholder");

        std::string prepOutside = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"textDocument/prepareRename\",\"params\":{"
            "\"textDocument\":{\"uri\":\"file:///outside_ws/foo.drn\"},\"position\":{\"line\":0,\"character\":0}}}",
            out);
        require(prepOutside.find("\"error\"") != std::string::npos, "prepareRename rejects unopened/outside doc");

        srv.handleMessage("{\"jsonrpc\":\"2.0\",\"method\":\"workspace/didChangeConfiguration\",\"params\":{\"settings\":{}}}", out);
        srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"method\":\"workspace/didChangeWatchedFiles\",\"params\":{\"changes\":[{\"uri\":\"" +
            helperUri + "\",\"type\":2},{\"uri\":\"" + helperUri + "\",\"type\":3}]}}",
            out);

        // JSON parser depth > 64 & unicode escape
        std::string deepJson(70, '[');
        deepJson += std::string(70, ']');
        std::string deepErr = srv.handleMessage(deepJson, out);
        require(deepErr.find("-32700") != std::string::npos, "LSP JSON parser rejects depth > 64");

        std::string uEsc = srv.handleMessage(
            "{\"jsonrpc\":\"2.0\",\"id\":15,\"method\":\"workspace/symbol\",\"params\":{\"query\":\"\\u0063omp\"}}",
            out);
        require(uEsc.find("\"result\"") != std::string::npos, "LSP JSON parser decodes \\uXXXX");

        // Oversized > 1 MiB document truncation
        std::string bigDoc(lsp::DocumentAnalysis::kMaxDocBytes + 128, ' ');
        bigDoc.replace(0, 10, "let x = 1\n");
        auto bigAnalysis = lsp::analyzeDocument("file:///big.drn", bigDoc, 1, lsp::PositionEncoding::Utf16);
        require(bigAnalysis->truncated, "Document > 1 MiB marked truncated");

        fs::remove_all(tmpDir, ec);
    }
}

} // namespace

int main() {
    std::cout << "Dragon Unit Tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
