#include "lexer.h"

#include <cctype>
#include <cstdint>
#include <sstream>
#include <unordered_map>

namespace dragon {

namespace {

bool isAsciiAlpha(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return (uc >= 'a' && uc <= 'z') || (uc >= 'A' && uc <= 'Z');
}

bool isAsciiDigit(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return uc >= '0' && uc <= '9';
}

bool isIdentStart(char c) {
    return isAsciiAlpha(c) || c == '_';
}

bool isIdentContinue(char c) {
    return isAsciiAlpha(c) || isAsciiDigit(c) || c == '_';
}

TokenType keywordOrIdentifier(const std::string& word) {
    static const std::unordered_map<std::string, TokenType> keywords = {
        {"let", TokenType::KW_LET},
        {"const", TokenType::KW_CONST},
        {"say", TokenType::KW_SAY},
        {"if", TokenType::KW_IF},
        {"else", TokenType::KW_ELSE},
        {"while", TokenType::KW_WHILE},
        {"for", TokenType::KW_FOR},
        {"in", TokenType::KW_IN},
        {"def", TokenType::KW_DEF},
        {"fn", TokenType::KW_FN},
        {"return", TokenType::KW_RETURN},
        {"break", TokenType::KW_BREAK},
        {"continue", TokenType::KW_CONTINUE},
        {"true", TokenType::KW_TRUE},
        {"false", TokenType::KW_FALSE},
        {"null", TokenType::KW_NULL},
        {"try", TokenType::KW_TRY},
        {"catch", TokenType::KW_CATCH},
        {"finally", TokenType::KW_FINALLY},
        {"throw", TokenType::KW_THROW},
        {"struct", TokenType::KW_STRUCT},
        {"this", TokenType::KW_THIS},
        {"import", TokenType::KW_IMPORT},
        {"export", TokenType::KW_EXPORT},
        {"as", TokenType::KW_AS},
    };
    auto it = keywords.find(word);
    return it != keywords.end() ? it->second : TokenType::IDENTIFIER;
}

} // namespace

std::string tokenTypeName(TokenType type) {
    switch (type) {
        case TokenType::KW_LET: return "KW_LET";
        case TokenType::KW_CONST: return "KW_CONST";
        case TokenType::KW_SAY: return "KW_SAY";
        case TokenType::KW_IF: return "KW_IF";
        case TokenType::KW_ELSE: return "KW_ELSE";
        case TokenType::KW_WHILE: return "KW_WHILE";
        case TokenType::KW_FOR: return "KW_FOR";
        case TokenType::KW_IN: return "KW_IN";
        case TokenType::KW_DEF: return "KW_DEF";
        case TokenType::KW_FN: return "KW_FN";
        case TokenType::KW_RETURN: return "KW_RETURN";
        case TokenType::KW_BREAK: return "KW_BREAK";
        case TokenType::KW_CONTINUE: return "KW_CONTINUE";
        case TokenType::KW_TRUE: return "KW_TRUE";
        case TokenType::KW_FALSE: return "KW_FALSE";
        case TokenType::KW_NULL: return "KW_NULL";
        case TokenType::KW_TRY: return "KW_TRY";
        case TokenType::KW_CATCH: return "KW_CATCH";
        case TokenType::KW_FINALLY: return "KW_FINALLY";
        case TokenType::KW_THROW: return "KW_THROW";
        case TokenType::KW_STRUCT: return "KW_STRUCT";
        case TokenType::KW_THIS: return "KW_THIS";
        case TokenType::KW_IMPORT: return "KW_IMPORT";
        case TokenType::KW_EXPORT: return "KW_EXPORT";
        case TokenType::KW_AS: return "KW_AS";
        case TokenType::IDENTIFIER: return "IDENTIFIER";
        case TokenType::INT_LITERAL: return "INT_LITERAL";
        case TokenType::FLOAT_LITERAL: return "FLOAT_LITERAL";
        case TokenType::STRING_LITERAL: return "STRING_LITERAL";
        case TokenType::STRING_INTERP_BEGIN: return "STRING_INTERP_BEGIN";
        case TokenType::STRING_INTERP_MID: return "STRING_INTERP_MID";
        case TokenType::STRING_INTERP_END: return "STRING_INTERP_END";
        case TokenType::PLUS: return "PLUS";
        case TokenType::MINUS: return "MINUS";
        case TokenType::STAR: return "STAR";
        case TokenType::SLASH: return "SLASH";
        case TokenType::PERCENT: return "PERCENT";
        case TokenType::EQUAL: return "EQUAL";
        case TokenType::PLUS_EQUAL: return "PLUS_EQUAL";
        case TokenType::MINUS_EQUAL: return "MINUS_EQUAL";
        case TokenType::STAR_EQUAL: return "STAR_EQUAL";
        case TokenType::SLASH_EQUAL: return "SLASH_EQUAL";
        case TokenType::PERCENT_EQUAL: return "PERCENT_EQUAL";
        case TokenType::EQUAL_EQUAL: return "EQUAL_EQUAL";
        case TokenType::BANG: return "BANG";
        case TokenType::BANG_EQUAL: return "BANG_EQUAL";
        case TokenType::LESS: return "LESS";
        case TokenType::LESS_EQUAL: return "LESS_EQUAL";
        case TokenType::GREATER: return "GREATER";
        case TokenType::GREATER_EQUAL: return "GREATER_EQUAL";
        case TokenType::AND_AND: return "AND_AND";
        case TokenType::OR_OR: return "OR_OR";
        case TokenType::ARROW: return "ARROW";
        case TokenType::LPAREN: return "LPAREN";
        case TokenType::RPAREN: return "RPAREN";
        case TokenType::LBRACE: return "LBRACE";
        case TokenType::RBRACE: return "RBRACE";
        case TokenType::LBRACKET: return "LBRACKET";
        case TokenType::RBRACKET: return "RBRACKET";
        case TokenType::COMMA: return "COMMA";
        case TokenType::COLON: return "COLON";
        case TokenType::DOT: return "DOT";
        case TokenType::ELLIPSIS: return "ELLIPSIS";
        case TokenType::SEMICOLON: return "SEMICOLON";
        case TokenType::NEWLINE: return "NEWLINE";
        case TokenType::END_OF_FILE: return "END_OF_FILE";
    }
    return "UNKNOWN";
}

std::string formatTokens(const std::vector<Token>& tokens) {
    std::ostringstream out;
    for (const auto& tok : tokens) {
        out << tok.span.line << ":" << tok.span.column << "\t"
            << tokenTypeName(tok.type);
        if (!tok.lexeme.empty() && tok.type != TokenType::NEWLINE) {
            out << "\t" << tok.lexeme;
        }
        out << "\n";
    }
    return out.str();
}

Lexer::Lexer(std::string source, std::string filename)
    : source_(std::move(source)), filename_(std::move(filename)) {}

bool Lexer::isAtEnd() const {
    return pos_ >= source_.size();
}

char Lexer::peek() const {
    return isAtEnd() ? '\0' : source_[pos_];
}

char Lexer::peekNext() const {
    return (pos_ + 1 >= source_.size()) ? '\0' : source_[pos_ + 1];
}

char Lexer::advance() {
    char c = source_[pos_++];
    if (c == '\n') {
        line_++;
        col_ = 1;
    } else {
        col_++;
    }
    return c;
}

SourceSpan Lexer::makeSpan(size_t startOffset, size_t startLine, size_t startCol) const {
    return SourceSpan{filename_, startLine, startCol, startOffset, pos_};
}

void Lexer::skipHorizontalWhitespace() {
    while (!isAtEnd()) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r') {
            advance();
        } else {
            break;
        }
    }
}

void Lexer::skipLineComment() {
    while (!isAtEnd() && peek() != '\n') {
        advance();
    }
}

Token Lexer::scanIdentifierOrKeyword() {
    size_t startOffset = pos_;
    size_t startLine = line_;
    size_t startCol = col_;
    while (!isAtEnd() && isIdentContinue(peek())) {
        advance();
    }
    std::string word = source_.substr(startOffset, pos_ - startOffset);
    TokenType type = keywordOrIdentifier(word);
    return Token{type, word, makeSpan(startOffset, startLine, startCol)};
}

Token Lexer::scanNumber() {
    size_t startOffset = pos_;
    size_t startLine = line_;
    size_t startCol = col_;

    while (!isAtEnd() && isAsciiDigit(peek())) {
        advance();
    }

    bool isFloat = false;
    if (peek() == '.') {
        if (!isAsciiDigit(peekNext())) {
            advance();
            throw DragonError(ErrorCategory::Lexical,
                              makeSpan(startOffset, startLine, startCol),
                              "Malformed numeric literal: expected digit after '.'");
        }
        isFloat = true;
        advance();
        while (!isAtEnd() && isAsciiDigit(peek())) {
            advance();
        }
        if (peek() == '.') {
            advance();
            throw DragonError(ErrorCategory::Lexical,
                              makeSpan(startOffset, startLine, startCol),
                              "Malformed numeric literal: multiple decimal points");
        }
    }

    if (!isAtEnd() && isIdentStart(peek())) {
        advance();
        throw DragonError(ErrorCategory::Lexical,
                          makeSpan(startOffset, startLine, startCol),
                          "Malformed numeric literal: unexpected identifier suffix");
    }

    std::string text = source_.substr(startOffset, pos_ - startOffset);
    return Token{isFloat ? TokenType::FLOAT_LITERAL : TokenType::INT_LITERAL,
                 text,
                 makeSpan(startOffset, startLine, startCol)};
}

Token Lexer::scanString(bool isContinuation) {
    size_t startOffset = pos_;
    size_t startLine = line_;
    size_t startCol = col_;

    if (!isContinuation) {
        advance(); // opening '"'
    }
    std::string value;

    while (!isAtEnd()) {
        char c = peek();
        if (c == '"') {
            advance(); // closing '"'
            TokenType tt = isContinuation ? TokenType::STRING_INTERP_END : TokenType::STRING_LITERAL;
            return Token{tt, value, makeSpan(startOffset, startLine, startCol)};
        }
        if (c == '\n') {
            throw DragonError(ErrorCategory::Lexical,
                              makeSpan(startOffset, startLine, startCol),
                              "Unterminated string literal");
        }
        if (c == '$' && peekNext() == '{') {
            advance(); // '$'
            advance(); // '{'
            interpBraceStack_.push_back(0);
            TokenType tt = isContinuation ? TokenType::STRING_INTERP_MID : TokenType::STRING_INTERP_BEGIN;
            return Token{tt, value, makeSpan(startOffset, startLine, startCol)};
        }
        if (c == '\\') {
            size_t escOffset = pos_;
            size_t escLine = line_;
            size_t escCol = col_;
            advance();
            if (isAtEnd()) {
                throw DragonError(ErrorCategory::Lexical,
                                  makeSpan(startOffset, startLine, startCol),
                                  "Unterminated string literal");
            }
            char esc = advance();
            switch (esc) {
                case 'n': value.push_back('\n'); break;
                case 't': value.push_back('\t'); break;
                case 'r': value.push_back('\r'); break;
                case '\\': value.push_back('\\'); break;
                case '"': value.push_back('"'); break;
                case '0': value.push_back('\0'); break;
                case '$': value.push_back('$'); break;
                default:
                    throw DragonError(ErrorCategory::Lexical,
                                      makeSpan(escOffset, escLine, escCol),
                                      std::string("Invalid escape sequence '\\") + esc + "'");
            }
            continue;
        }
        value.push_back(advance());
    }

    throw DragonError(ErrorCategory::Lexical,
                      makeSpan(startOffset, startLine, startCol),
                      "Unterminated string literal");
}

std::vector<Token> Lexer::tokenize() {
    for (size_t i = 0; i < source_.size();) {
        unsigned char b0 = static_cast<unsigned char>(source_[i]);
        size_t len = 1;
        uint32_t cp = b0;
        if (b0 <= 0x7F) {
            len = 1;
        } else if ((b0 & 0xE0) == 0xC0) {
            len = 2;
            cp = b0 & 0x1F;
        } else if ((b0 & 0xF0) == 0xE0) {
            len = 3;
            cp = b0 & 0x0F;
        } else if ((b0 & 0xF8) == 0xF0) {
            len = 4;
            cp = b0 & 0x07;
        } else {
            throw DragonError(ErrorCategory::Lexical,
                              SourceSpan{filename_, 1, 1, i, i + 1},
                              "Invalid UTF-8 leading byte");
        }
        if (i + len > source_.size()) {
            throw DragonError(ErrorCategory::Lexical,
                              SourceSpan{filename_, 1, 1, i, source_.size()},
                              "Truncated UTF-8 sequence");
        }
        for (size_t k = 1; k < len; ++k) {
            unsigned char bk = static_cast<unsigned char>(source_[i + k]);
            if ((bk & 0xC0) != 0x80) {
                throw DragonError(ErrorCategory::Lexical,
                                  SourceSpan{filename_, 1, 1, i, i + k + 1},
                                  "Invalid UTF-8 continuation byte");
            }
            cp = (cp << 6) | (bk & 0x3F);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) ||
            (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
            throw DragonError(ErrorCategory::Lexical,
                              SourceSpan{filename_, 1, 1, i, i + len},
                              "Invalid UTF-8 codepoint (overlong, surrogate, or out of range)");
        }
        i += len;
    }

    std::vector<Token> tokens;

    while (!isAtEnd()) {
        skipHorizontalWhitespace();
        if (isAtEnd()) {
            break;
        }

        char c = peek();

        if (c == '#') {
            skipLineComment();
            continue;
        }
        if (c == '/' && peekNext() == '/') {
            skipLineComment();
            continue;
        }

        if (c == '\n') {
            size_t startOffset = pos_;
            size_t startLine = line_;
            size_t startCol = col_;
            advance();
            if (parenBracketDepth_ == 0 && interpBraceStack_.empty()) {
                tokens.push_back(Token{TokenType::NEWLINE, "\\n",
                                       makeSpan(startOffset, startLine, startCol)});
            }
            continue;
        }

        if (isIdentStart(c)) {
            tokens.push_back(scanIdentifierOrKeyword());
            continue;
        }

        if (isAsciiDigit(c)) {
            tokens.push_back(scanNumber());
            continue;
        }

        if (c == '"') {
            tokens.push_back(scanString(false));
            continue;
        }

        size_t startOffset = pos_;
        size_t startLine = line_;
        size_t startCol = col_;
        advance();

        switch (c) {
            case '+':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::PLUS_EQUAL, "+=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::PLUS, "+", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '-':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::MINUS_EQUAL, "-=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::MINUS, "-", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '*':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::STAR_EQUAL, "*=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::STAR, "*", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '/':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::SLASH_EQUAL, "/=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::SLASH, "/", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '%':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::PERCENT_EQUAL, "%=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::PERCENT, "%", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '(':
                parenBracketDepth_++;
                tokens.push_back(Token{TokenType::LPAREN, "(", makeSpan(startOffset, startLine, startCol)});
                break;
            case ')':
                if (parenBracketDepth_ > 0) parenBracketDepth_--;
                tokens.push_back(Token{TokenType::RPAREN, ")", makeSpan(startOffset, startLine, startCol)});
                break;
            case '{':
                if (!interpBraceStack_.empty()) {
                    interpBraceStack_.back()++;
                }
                tokens.push_back(Token{TokenType::LBRACE, "{", makeSpan(startOffset, startLine, startCol)});
                break;
            case '}':
                if (!interpBraceStack_.empty()) {
                    if (interpBraceStack_.back() == 0) {
                        interpBraceStack_.pop_back();
                        tokens.push_back(scanString(true));
                        break;
                    }
                    interpBraceStack_.back()--;
                }
                tokens.push_back(Token{TokenType::RBRACE, "}", makeSpan(startOffset, startLine, startCol)});
                break;
            case '[':
                parenBracketDepth_++;
                tokens.push_back(Token{TokenType::LBRACKET, "[", makeSpan(startOffset, startLine, startCol)});
                break;
            case ']':
                if (parenBracketDepth_ > 0) parenBracketDepth_--;
                tokens.push_back(Token{TokenType::RBRACKET, "]", makeSpan(startOffset, startLine, startCol)});
                break;
            case ',':
                tokens.push_back(Token{TokenType::COMMA, ",", makeSpan(startOffset, startLine, startCol)});
                break;
            case ':':
                tokens.push_back(Token{TokenType::COLON, ":", makeSpan(startOffset, startLine, startCol)});
                break;
            case '.':
                if (peek() == '.' && peekNext() == '.') {
                    advance();
                    advance();
                    tokens.push_back(Token{TokenType::ELLIPSIS, "...", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::DOT, ".", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case ';':
                tokens.push_back(Token{TokenType::SEMICOLON, ";", makeSpan(startOffset, startLine, startCol)});
                break;
            case '=':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::EQUAL_EQUAL, "==", makeSpan(startOffset, startLine, startCol)});
                } else if (peek() == '>') {
                    advance();
                    tokens.push_back(Token{TokenType::ARROW, "=>", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::EQUAL, "=", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '!':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::BANG_EQUAL, "!=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::BANG, "!", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '<':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::LESS_EQUAL, "<=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::LESS, "<", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '>':
                if (peek() == '=') {
                    advance();
                    tokens.push_back(Token{TokenType::GREATER_EQUAL, ">=", makeSpan(startOffset, startLine, startCol)});
                } else {
                    tokens.push_back(Token{TokenType::GREATER, ">", makeSpan(startOffset, startLine, startCol)});
                }
                break;
            case '&':
                if (peek() == '&') {
                    advance();
                    tokens.push_back(Token{TokenType::AND_AND, "&&", makeSpan(startOffset, startLine, startCol)});
                } else {
                    throw DragonError(ErrorCategory::Lexical,
                                      makeSpan(startOffset, startLine, startCol),
                                      "Unexpected character '&' (did you mean '&&'?)");
                }
                break;
            case '|':
                if (peek() == '|') {
                    advance();
                    tokens.push_back(Token{TokenType::OR_OR, "||", makeSpan(startOffset, startLine, startCol)});
                } else {
                    throw DragonError(ErrorCategory::Lexical,
                                      makeSpan(startOffset, startLine, startCol),
                                      "Unexpected character '|' (did you mean '||'?)");
                }
                break;
            default: {
                std::string charDesc(1, c);
                throw DragonError(ErrorCategory::Lexical,
                                  makeSpan(startOffset, startLine, startCol),
                                  "Unrecognized character '" + charDesc + "'");
            }
        }
    }

    if (!interpBraceStack_.empty()) {
        throw DragonError(ErrorCategory::Lexical,
                          SourceSpan{filename_, line_, col_, pos_, pos_},
                          "Unterminated string interpolation '${...}'");
    }

    tokens.push_back(Token{TokenType::END_OF_FILE, "", SourceSpan{filename_, line_, col_, pos_, pos_}});
    return tokens;
}

std::vector<Token> tokenize(const std::string& code, const std::string& filename) {
    Lexer lexer(code, filename);
    return lexer.tokenize();
}

} // namespace dragon
