#include "ast.h"
#include "diagnostic.h"
#include "interpreter.h"
#include "lexer.h"
#include "parser.h"
#include "semantic.h"

#include <cassert>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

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

} // namespace

int main() {
    std::cout << "Dragon Unit Tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
