#include <iostream>
#include <vector>
#include <cctype>
#include <string>
using namespace std;

enum TokenType { NUMBER, OPERATOR, LPAREN, RPAREN };

struct Token {
    TokenType type;
    string value;
};

vector<Token> tokenize(const string& expr) {
    vector<Token> tokens;
    int i = 0;
    while (i < expr.length()) {
        char ch = expr[i];
        if (isspace(ch)) {
            i++;
            continue;
        } else if (isdigit(ch)) {
            string num;
            while (i < expr.length() && isdigit(expr[i])) {
                num += expr[i++];
            }
            tokens.push_back({ NUMBER, num });
        } else if (ch == '+' || ch == '-' || ch == '*' || ch == '/') {
            tokens.push_back({ OPERATOR, string(1, ch) });
            i++;
        } else if (ch == '(') {
            tokens.push_back({ LPAREN, "(" });
            i++;
        } else if (ch == ')') {
            tokens.push_back({ RPAREN, ")" });
            i++;
        } else {
            cout << "Invalid character: " << ch << endl;
            i++;
        }
    }
    return tokens;
}

int main() {
    string input = "5 + 3 * (2 - 1)";
    vector<Token> tokens = tokenize(input);

    cout << "Tokens:\n";
    for (auto& token : tokens) {
        cout << "Type: ";
        switch (token.type) {
            case NUMBER: cout << "NUMBER"; break;
            case OPERATOR: cout << "OPERATOR"; break;
            case LPAREN: cout << "LPAREN"; break;
            case RPAREN: cout << "RPAREN"; break;
        }
        cout << ", Value: " << token.value << endl;
    }

    return 0;
}
