#include <iostream>
#include <sstream>
#include <vector>
#include <unordered_map>
#include <cctype>
#include <memory>

using namespace std;

// ---------- TOKENIZER ----------
enum TokenType { NUMBER, IDENTIFIER, OPERATOR, LPAREN, RPAREN, LET, EQUAL, END };

struct Token {
    TokenType type;
    string value;
};

vector<Token> tokenize(const string &input) {
    vector<Token> tokens;
    int i = 0;

    while (i < input.size()) {
        if (isspace(input[i])) { i++; continue; }

        if (isdigit(input[i])) {
            string num;
            while (isdigit(input[i])) num += input[i++];
            tokens.push_back({ NUMBER, num });
        } else if (isalpha(input[i])) {
            string id;
            while (isalnum(input[i])) id += input[i++];
            if (id == "let") tokens.push_back({ LET, id });
            else tokens.push_back({ IDENTIFIER, id });
        } else {
            switch (input[i]) {
                case '+': case '-': case '*': case '/':
                    tokens.push_back({ OPERATOR, string(1, input[i++]) }); break;
                case '=': tokens.push_back({ EQUAL, "=" }); i++; break;
                case '(': tokens.push_back({ LPAREN, "(" }); i++; break;
                case ')': tokens.push_back({ RPAREN, ")" }); i++; break;
                default: throw runtime_error("Unknown character: " + string(1, input[i]));
            }
        }
    }
    tokens.push_back({ END, "" });
    return tokens;
}
int main() {
    string input = "let sum = 5 + 3 * (2 + 1)";
    vector<Token> tokens = tokenize(input);

    for (auto &token : tokens) {
        cout << "Token: " << token.value << " | Type: " << token.type << endl;
    }

    return 0;
}
