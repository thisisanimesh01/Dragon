#include "stdlib_data.h"

#include "interpreter.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace dragon {

namespace {

constexpr size_t kMaxBytesLen = 16ULL * 1024ULL * 1024ULL;
constexpr size_t kMaxCsvBytes = 16ULL * 1024ULL * 1024ULL;
constexpr size_t kMaxCsvRows = 100000;
constexpr size_t kMaxCsvCols = 1000;
constexpr size_t kMaxRegexPatternLen = 4096;
constexpr size_t kMaxRegexStates = 2048;
constexpr size_t kMaxRegexInputLen = 1024ULL * 1024ULL;
constexpr size_t kMaxRegexMatches = 10000;
constexpr size_t kMaxRegexOutputLen = 16ULL * 1024ULL * 1024ULL;

template <typename Fn>
void addFn(const ModulePtr& mod, const std::string& name, size_t minA, size_t maxA, Fn&& fn) {
    mod->exports[name] = Value(std::make_shared<BuiltinFunction>(name, minA, maxA, std::forward<Fn>(fn)));
}

std::vector<uint8_t> extractBytes(const Value& v, const char* fnName, const SourceSpan& sp) {
    if (!v.isList()) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() expects a byte list");
    }
    const auto& vec = *v.asList();
    if (vec.size() > kMaxBytesLen) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() byte list exceeds 16 MiB limit");
    }
    std::vector<uint8_t> out;
    out.reserve(vec.size());
    for (const auto& el : vec) {
        if (!el.isInt()) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() byte elements must be ints");
        }
        int64_t b = el.asInt();
        if (b < 0 || b > 255) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() byte value out of range 0..255");
        }
        out.push_back(static_cast<uint8_t>(b));
    }
    return out;
}

Value bytesToValue(const std::vector<uint8_t>& bytes) {
    auto list = std::make_shared<std::vector<Value>>();
    list->reserve(bytes.size());
    for (uint8_t b : bytes) {
        list->push_back(Value(static_cast<int64_t>(b)));
    }
    return Value(list);
}

bool isValidUtf8(const uint8_t* data, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t b = data[i];
        if (b <= 0x7F) {
            i++;
        } else if ((b & 0xE0) == 0xC0) {
            if (i + 1 >= len) return false;
            uint8_t c1 = data[i + 1];
            if ((c1 & 0xC0) != 0x80) return false;
            uint32_t cp = ((b & 0x1F) << 6) | (c1 & 0x3F);
            if (cp < 0x80) return false;
            i += 2;
        } else if ((b & 0xF0) == 0xE0) {
            if (i + 2 >= len) return false;
            uint8_t c1 = data[i + 1], c2 = data[i + 2];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
            uint32_t cp = ((b & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
            i += 3;
        } else if ((b & 0xF8) == 0xF0) {
            if (i + 3 >= len) return false;
            uint8_t c1 = data[i + 1], c2 = data[i + 2], c3 = data[i + 3];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
            uint32_t cp = ((b & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

bool parseEndian(const Value& v, const char* fnName, const SourceSpan& sp) {
    if (!v.isString()) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() endianness must be \"big\" or \"little\"");
    }
    if (v.asString() == "big") return true;
    if (v.asString() == "little") return false;
    throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() endianness must be \"big\" or \"little\"");
}

// -------------------- Thompson NFA Regex Engine (Linear-Time, No Backtracking) --------------------

class ThompsonRegex {
public:
    struct CharClass {
        bool negated = false;
        bool anyExceptNl = false;
        std::vector<bool> bitmap; // 256 entries
        CharClass() : bitmap(256, false) {}
        bool matches(uint8_t c) const {
            if (anyExceptNl) return c != '\n';
            bool hit = bitmap[c];
            return negated ? !hit : hit;
        }
    };

    enum class StateKind { SPLIT, CHAR, MATCH, ANCHOR_START, ANCHOR_END };

    struct State {
        StateKind kind = StateKind::SPLIT;
        int out1 = -1;
        int out2 = -1;
        CharClass cc;
    };

    explicit ThompsonRegex(const std::string& pattern, const SourceSpan& span)
        : pat_(pattern), span_(span) {
        if (pat_.size() > kMaxRegexPatternLen) {
            throw DragonError(ErrorCategory::Runtime, span_, "Regex pattern exceeds 4096-byte limit");
        }
        compile();
    }

    bool findNext(const std::string& text, size_t fromPos, size_t& outStart, size_t& outEnd) const {
        if (text.size() > kMaxRegexInputLen) {
            throw DragonError(ErrorCategory::Runtime, span_, "Regex input exceeds 1 MiB limit");
        }
        if (fromPos > text.size()) return false;

        const size_t numStates = states_.size();
        std::vector<int> cur, next;
        cur.reserve(numStates);
        next.reserve(numStates);
        std::vector<size_t> curStart(numStates, std::numeric_limits<size_t>::max());
        std::vector<size_t> nextStart(numStates, std::numeric_limits<size_t>::max());
        std::vector<int> vis(numStates, 0);
        int gen = 1;

        auto addState = [&](std::vector<int>& list, std::vector<size_t>& startArr,
                            int s, size_t startPos, size_t pos, auto& self) -> void {
            if (s < 0) return;
            size_t idx = static_cast<size_t>(s);
            if (vis[idx] == gen) {
                if (startPos >= startArr[idx]) return;
                startArr[idx] = startPos;
            } else {
                vis[idx] = gen;
                startArr[idx] = startPos;
                const State& st = states_[idx];
                if (st.kind == StateKind::CHAR || st.kind == StateKind::MATCH) {
                    list.push_back(s);
                    return;
                }
            }
            const State& st = states_[idx];
            if (st.kind == StateKind::SPLIT) {
                self(list, startArr, st.out1, startPos, pos, self);
                self(list, startArr, st.out2, startPos, pos, self);
            } else if (st.kind == StateKind::ANCHOR_START) {
                if (pos == 0) self(list, startArr, st.out1, startPos, pos, self);
            } else if (st.kind == StateKind::ANCHOR_END) {
                if (pos == text.size()) self(list, startArr, st.out1, startPos, pos, self);
            }
        };

        bool matched = false;
        size_t bestStart = 0;
        size_t bestEnd = 0;

        for (size_t pos = fromPos; pos <= text.size(); ++pos) {
            if (!matched) {
                // Seed a new match attempt starting at `pos` while keeping existing active threads.
                gen++;
                for (int s : cur) {
                    vis[static_cast<size_t>(s)] = gen;
                }
                addState(cur, curStart, startState_, pos, pos, addState);
            }

            for (int s : cur) {
                if (states_[static_cast<size_t>(s)].kind == StateKind::MATCH) {
                    size_t st = curStart[static_cast<size_t>(s)];
                    if (!matched || st < bestStart || (st == bestStart && pos > bestEnd)) {
                        matched = true;
                        bestStart = st;
                        bestEnd = pos;
                    }
                }
            }

            if (pos == text.size()) break;

            uint8_t ch = static_cast<uint8_t>(text[pos]);
            next.clear();
            gen++;
            for (int s : cur) {
                size_t idx = static_cast<size_t>(s);
                if (matched && curStart[idx] > bestStart) continue;
                const State& st = states_[idx];
                if (st.kind == StateKind::CHAR && st.cc.matches(ch)) {
                    addState(next, nextStart, st.out1, curStart[idx], pos + 1, addState);
                }
            }
            cur.swap(next);
            curStart.swap(nextStart);
            if (matched && cur.empty()) break;
        }

        if (matched) {
            outStart = bestStart;
            outEnd = bestEnd;
            return true;
        }
        return false;
    }

private:
    struct Frag {
        int start = -1;
        std::vector<int*> outs;
    };

    std::string pat_;
    SourceSpan span_;
    size_t pos_ = 0;
    std::vector<State> states_;
    int startState_ = -1;

    int newState(StateKind k) {
        if (states_.size() >= kMaxRegexStates) {
            throw DragonError(ErrorCategory::Runtime, span_, "Regex NFA state limit (2048) exceeded");
        }
        states_.push_back(State{});
        states_.back().kind = k;
        return static_cast<int>(states_.size() - 1);
    }

    void patch(const std::vector<int*>& outs, int target) {
        for (int* p : outs) *p = target;
    }

    void compile() {
        states_.reserve(64);
        Frag f = parseAlt();
        if (pos_ != pat_.size()) {
            throw DragonError(ErrorCategory::Runtime, span_, "Unexpected ')' in regex pattern");
        }
        int matchSt = newState(StateKind::MATCH);
        patch(f.outs, matchSt);
        startState_ = f.start;
    }

    Frag parseAlt() {
        Frag lhs = parseConcat();
        while (pos_ < pat_.size() && pat_[pos_] == '|') {
            pos_++;
            Frag rhs = parseConcat();
            int sp = newState(StateKind::SPLIT);
            states_[static_cast<size_t>(sp)].out1 = lhs.start;
            states_[static_cast<size_t>(sp)].out2 = rhs.start;
            Frag res;
            res.start = sp;
            res.outs = std::move(lhs.outs);
            res.outs.insert(res.outs.end(), rhs.outs.begin(), rhs.outs.end());
            lhs = std::move(res);
        }
        return lhs;
    }

    Frag parseConcat() {
        if (pos_ >= pat_.size() || pat_[pos_] == '|' || pat_[pos_] == ')') {
            int sp = newState(StateKind::SPLIT);
            return Frag{sp, {&states_[static_cast<size_t>(sp)].out1}};
        }
        Frag acc = parseQuant();
        while (pos_ < pat_.size() && pat_[pos_] != '|' && pat_[pos_] != ')') {
            Frag next = parseQuant();
            patch(acc.outs, next.start);
            acc.outs = std::move(next.outs);
        }
        return acc;
    }

    Frag parseQuant() {
        Frag atom = parseAtom();
        if (pos_ < pat_.size()) {
            char q = pat_[pos_];
            if (q == '*') {
                pos_++;
                int sp = newState(StateKind::SPLIT);
                states_[static_cast<size_t>(sp)].out1 = atom.start;
                patch(atom.outs, sp);
                return Frag{sp, {&states_[static_cast<size_t>(sp)].out2}};
            }
            if (q == '+') {
                pos_++;
                int sp = newState(StateKind::SPLIT);
                states_[static_cast<size_t>(sp)].out1 = atom.start;
                patch(atom.outs, sp);
                return Frag{atom.start, {&states_[static_cast<size_t>(sp)].out2}};
            }
            if (q == '?') {
                pos_++;
                int sp = newState(StateKind::SPLIT);
                states_[static_cast<size_t>(sp)].out1 = atom.start;
                Frag res{sp, std::move(atom.outs)};
                res.outs.push_back(&states_[static_cast<size_t>(sp)].out2);
                return res;
            }
            if (q == '{') {
                throw DragonError(ErrorCategory::Runtime, span_,
                                  "Unsupported regex quantifier '{...}'; supported quantifiers are *, +, ?");
            }
        }
        return atom;
    }

    void addEscapeClass(CharClass& cc, char esc) {
        switch (esc) {
            case 'd':
                for (int c = '0'; c <= '9'; ++c) cc.bitmap[static_cast<size_t>(c)] = true;
                break;
            case 'D':
                for (int c = 0; c < 256; ++c) cc.bitmap[static_cast<size_t>(c)] = !(c >= '0' && c <= '9');
                break;
            case 'w':
                for (int c = 0; c < 256; ++c) {
                    cc.bitmap[static_cast<size_t>(c)] =
                        (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
                }
                break;
            case 'W':
                for (int c = 0; c < 256; ++c) {
                    bool isW = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
                    cc.bitmap[static_cast<size_t>(c)] = !isW;
                }
                break;
            case 's':
                for (unsigned char c : {' ', '\t', '\n', '\r', '\f', '\v'}) cc.bitmap[c] = true;
                break;
            case 'S':
                for (int c = 0; c < 256; ++c) {
                    cc.bitmap[static_cast<size_t>(c)] = !(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v');
                }
                break;
            case 'n': cc.bitmap['\n'] = true; break;
            case 'r': cc.bitmap['\r'] = true; break;
            case 't': cc.bitmap['\t'] = true; break;
            default:
                if (std::isdigit(static_cast<unsigned char>(esc))) {
                    throw DragonError(ErrorCategory::Runtime, span_,
                                      "Backreferences are not supported in Dragon linear-time regex");
                }
                cc.bitmap[static_cast<uint8_t>(esc)] = true;
                break;
        }
    }

    Frag parseAtom() {
        if (pos_ >= pat_.size()) {
            throw DragonError(ErrorCategory::Runtime, span_, "Unexpected end of regex pattern");
        }
        char c = pat_[pos_++];
        if (c == '*' || c == '+' || c == '?') {
            throw DragonError(ErrorCategory::Runtime, span_, "Dangling regex quantifier");
        }
        if (c == '(') {
            if (pos_ < pat_.size() && pat_[pos_] == '?') {
                throw DragonError(ErrorCategory::Runtime, span_,
                                  "Lookaround / '(?...)' extensions are not supported in Dragon regex");
            }
            Frag inner = parseAlt();
            if (pos_ >= pat_.size() || pat_[pos_] != ')') {
                throw DragonError(ErrorCategory::Runtime, span_, "Unclosed '(' in regex pattern");
            }
            pos_++;
            return inner;
        }
        if (c == '^') {
            int st = newState(StateKind::ANCHOR_START);
            return Frag{st, {&states_[static_cast<size_t>(st)].out1}};
        }
        if (c == '$') {
            int st = newState(StateKind::ANCHOR_END);
            return Frag{st, {&states_[static_cast<size_t>(st)].out1}};
        }
        if (c == '.') {
            int st = newState(StateKind::CHAR);
            states_[static_cast<size_t>(st)].cc.anyExceptNl = true;
            return Frag{st, {&states_[static_cast<size_t>(st)].out1}};
        }
        if (c == '[') {
            int st = newState(StateKind::CHAR);
            CharClass& cc = states_[static_cast<size_t>(st)].cc;
            if (pos_ < pat_.size() && pat_[pos_] == '^') {
                cc.negated = true;
                pos_++;
            }
            bool any = false;
            while (pos_ < pat_.size() && (pat_[pos_] != ']' || !any)) {
                any = true;
                uint8_t first = static_cast<uint8_t>(pat_[pos_++]);
                if (first == '\\') {
                    if (pos_ >= pat_.size()) {
                        throw DragonError(ErrorCategory::Runtime, span_, "Unterminated escape in character class");
                    }
                    char esc = pat_[pos_++];
                    addEscapeClass(cc, esc);
                    continue;
                }
                if (pos_ + 1 < pat_.size() && pat_[pos_] == '-' && pat_[pos_ + 1] != ']') {
                    pos_++; // '-'
                    uint8_t last = static_cast<uint8_t>(pat_[pos_++]);
                    if (first > last) {
                        throw DragonError(ErrorCategory::Runtime, span_, "Invalid character range in regex class");
                    }
                    for (uint32_t ch = first; ch <= last; ++ch) {
                        cc.bitmap[ch] = true;
                    }
                } else {
                    cc.bitmap[first] = true;
                }
            }
            if (pos_ >= pat_.size() || pat_[pos_] != ']') {
                throw DragonError(ErrorCategory::Runtime, span_, "Unclosed '[' in regex pattern");
            }
            pos_++;
            return Frag{st, {&states_[static_cast<size_t>(st)].out1}};
        }
        if (c == '\\') {
            if (pos_ >= pat_.size()) {
                throw DragonError(ErrorCategory::Runtime, span_, "Trailing '\\' in regex pattern");
            }
            char esc = pat_[pos_++];
            int st = newState(StateKind::CHAR);
            addEscapeClass(states_[static_cast<size_t>(st)].cc, esc);
            return Frag{st, {&states_[static_cast<size_t>(st)].out1}};
        }
        int st = newState(StateKind::CHAR);
        states_[static_cast<size_t>(st)].cc.bitmap[static_cast<uint8_t>(c)] = true;
        return Frag{st, {&states_[static_cast<size_t>(st)].out1}};
    }
};

// -------------------- Statistics Helpers --------------------

std::vector<double> extractNumericList(const Value& v, const char* fnName, const SourceSpan& sp) {
    if (!v.isList()) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() expects a list of numbers");
    }
    const auto& vec = *v.asList();
    if (vec.empty()) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() requires a non-empty list");
    }
    std::vector<double> out;
    out.reserve(vec.size());
    for (const auto& el : vec) {
        if (!el.isNumber()) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() elements must be numbers");
        }
        double d = el.toDouble();
        if (!std::isfinite(d)) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() does not allow NaN or Infinity");
        }
        out.push_back(d);
    }
    return out;
}

double welfordM2(const std::vector<double>& xs, double& outMean) {
    double mean = 0.0;
    double m2 = 0.0;
    for (size_t i = 0; i < xs.size(); ++i) {
        double delta = xs[i] - mean;
        mean += delta / static_cast<double>(i + 1);
        double delta2 = xs[i] - mean;
        m2 += delta * delta2;
    }
    outMean = mean;
    return m2;
}

} // namespace

bool populateDataStdlibModule(Interpreter&,
                              const std::string& name,
                              const ModulePtr& mod,
                              const SourceSpan& span) {
    (void)span;
    if (name == "std/bytes") {
        addFn(mod, "from_utf8", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "bytes.from_utf8() expects a string");
            const auto& s = args[0].asString();
            if (s.size() > kMaxBytesLen) throw DragonError(ErrorCategory::Runtime, sp, "bytes.from_utf8() exceeds 16 MiB limit");
            const auto* p = reinterpret_cast<const uint8_t*>(s.data());
            if (!isValidUtf8(p, s.size())) throw DragonError(ErrorCategory::Runtime, sp, "bytes.from_utf8() invalid UTF-8");
            return bytesToValue(std::vector<uint8_t>(p, p + s.size()));
        });
        addFn(mod, "to_utf8", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto bytes = extractBytes(args[0], "bytes.to_utf8", sp);
            if (!isValidUtf8(bytes.data(), bytes.size())) {
                throw DragonError(ErrorCategory::Runtime, sp, "bytes.to_utf8() invalid UTF-8 sequence");
            }
            return Value(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        });
        addFn(mod, "from_list", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            return bytesToValue(extractBytes(args[0], "bytes.from_list", sp));
        });
        addFn(mod, "zeros", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || args[0].asInt() < 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "bytes.zeros() expects a non-negative int");
            }
            size_t n = static_cast<size_t>(args[0].asInt());
            if (n > kMaxBytesLen) throw DragonError(ErrorCategory::Runtime, sp, "bytes.zeros() exceeds 16 MiB limit");
            return bytesToValue(std::vector<uint8_t>(n, 0));
        });
        addFn(mod, "len", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto b = extractBytes(args[0], "bytes.len", sp);
            return Value(static_cast<int64_t>(b.size()));
        });
        addFn(mod, "slice", 3, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto b = extractBytes(args[0], "bytes.slice", sp);
            if (!args[1].isInt() || !args[2].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "bytes.slice() start and end must be ints");
            }
            int64_t n = static_cast<int64_t>(b.size());
            int64_t s = std::max<int64_t>(0, std::min(args[1].asInt(), n));
            int64_t e = std::max<int64_t>(s, std::min(args[2].asInt(), n));
            return bytesToValue(std::vector<uint8_t>(b.begin() + s, b.begin() + e));
        });
        addFn(mod, "concat", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto a = extractBytes(args[0], "bytes.concat", sp);
            auto b = extractBytes(args[1], "bytes.concat", sp);
            if (a.size() + b.size() > kMaxBytesLen) {
                throw DragonError(ErrorCategory::Runtime, sp, "bytes.concat() exceeds 16 MiB limit");
            }
            a.insert(a.end(), b.begin(), b.end());
            return bytesToValue(a);
        });
        addFn(mod, "equals", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            return Value(extractBytes(args[0], "bytes.equals", sp) == extractBytes(args[1], "bytes.equals", sp));
        });
        addFn(mod, "compare", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto a = extractBytes(args[0], "bytes.compare", sp);
            auto b = extractBytes(args[1], "bytes.compare", sp);
            if (a < b) return Value(static_cast<int64_t>(-1));
            if (a > b) return Value(static_cast<int64_t>(1));
            return Value(static_cast<int64_t>(0));
        });
        addFn(mod, "from_int", 3, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "bytes.from_int() expects (int, int, string)");
            }
            int64_t val = args[0].asInt();
            int64_t size = args[1].asInt();
            if (size < 1 || size > 8) {
                throw DragonError(ErrorCategory::Runtime, sp, "bytes.from_int() size must be 1..8");
            }
            bool big = parseEndian(args[2], "bytes.from_int", sp);
            if (size < 8) {
                int64_t minSigned = -(int64_t(1) << (size * 8 - 1));
                int64_t maxUnsigned = (int64_t(1) << (size * 8)) - 1;
                if (val < minSigned || val > maxUnsigned) {
                    throw DragonError(ErrorCategory::Runtime, sp, "bytes.from_int() integer out of range for byte width");
                }
            }
            uint64_t uval = static_cast<uint64_t>(val);
            std::vector<uint8_t> out(static_cast<size_t>(size), 0);
            for (int64_t i = 0; i < size; ++i) {
                size_t idx = big ? static_cast<size_t>(size - 1 - i) : static_cast<size_t>(i);
                out[idx] = static_cast<uint8_t>((uval >> (i * 8)) & 0xFF);
            }
            return bytesToValue(out);
        });
        addFn(mod, "to_int", 2, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto b = extractBytes(args[0], "bytes.to_int", sp);
            if (b.empty() || b.size() > 8) {
                throw DragonError(ErrorCategory::Runtime, sp, "bytes.to_int() expects 1..8 bytes");
            }
            bool big = parseEndian(args[1], "bytes.to_int", sp);
            bool isSigned = false;
            if (args.size() == 3) {
                if (!args[2].isBool()) throw DragonError(ErrorCategory::Runtime, sp, "bytes.to_int() signed flag must be bool");
                isSigned = args[2].asBool();
            }
            uint64_t u = 0;
            for (size_t i = 0; i < b.size(); ++i) {
                size_t idx = big ? (b.size() - 1 - i) : i;
                u |= static_cast<uint64_t>(b[idx]) << (i * 8);
            }
            if (!isSigned) {
                if (b.size() == 8 && (u >> 63) != 0) {
                    throw DragonError(ErrorCategory::Runtime, sp, "bytes.to_int() unsigned 64-bit value overflows int64");
                }
                return Value(static_cast<int64_t>(u));
            }
            if (b.size() < 8) {
                uint64_t signBit = uint64_t(1) << (b.size() * 8 - 1);
                if (u & signBit) {
                    u |= (~uint64_t(0)) << (b.size() * 8);
                }
            }
            return Value(static_cast<int64_t>(u));
        });
        return true;
    }

    if (name == "std/encoding") {
        static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        addFn(mod, "base64_encode", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto in = extractBytes(args[0], "encoding.base64_encode", sp);
            std::string out;
            out.reserve(((in.size() + 2) / 3) * 4);
            for (size_t i = 0; i < in.size(); i += 3) {
                uint32_t b0 = in[i];
                uint32_t b1 = (i + 1 < in.size()) ? in[i + 1] : 0;
                uint32_t b2 = (i + 2 < in.size()) ? in[i + 2] : 0;
                uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
                out.push_back(kB64[(triple >> 18) & 0x3F]);
                out.push_back(kB64[(triple >> 12) & 0x3F]);
                out.push_back((i + 1 < in.size()) ? kB64[(triple >> 6) & 0x3F] : '=');
                out.push_back((i + 2 < in.size()) ? kB64[triple & 0x3F] : '=');
            }
            return Value(out);
        });
        addFn(mod, "base64_decode", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "encoding.base64_decode() expects a string");
            const std::string& s = args[0].asString();
            if (s.size() > kMaxBytesLen * 2) throw DragonError(ErrorCategory::Runtime, sp, "encoding.base64_decode() input too large");
            if (s.size() % 4 != 0) throw DragonError(ErrorCategory::Runtime, sp, "encoding.base64_decode() invalid length");
            if (s.empty()) return bytesToValue({});
            auto valOf = [&](char c) -> int {
                if (c >= 'A' && c <= 'Z') return c - 'A';
                if (c >= 'a' && c <= 'z') return c - 'a' + 26;
                if (c >= '0' && c <= '9') return c - '0' + 52;
                if (c == '+') return 62;
                if (c == '/') return 63;
                return -1;
            };
            std::vector<uint8_t> out;
            out.reserve((s.size() / 4) * 3);
            for (size_t i = 0; i < s.size(); i += 4) {
                char c0 = s[i], c1 = s[i + 1], c2 = s[i + 2], c3 = s[i + 3];
                int v0 = valOf(c0), v1 = valOf(c1);
                if (v0 < 0 || v1 < 0) throw DragonError(ErrorCategory::Runtime, sp, "encoding.base64_decode() invalid base64 char");
                bool pad2 = (c2 == '=');
                bool pad3 = (c3 == '=');
                if (pad2 && !pad3) throw DragonError(ErrorCategory::Runtime, sp, "encoding.base64_decode() invalid padding");
                if ((pad2 || pad3) && (i + 4 != s.size())) {
                    throw DragonError(ErrorCategory::Runtime, sp, "encoding.base64_decode() padding before end");
                }
                int v2 = pad2 ? 0 : valOf(c2);
                int v3 = pad3 ? 0 : valOf(c3);
                if (v2 < 0 || v3 < 0) throw DragonError(ErrorCategory::Runtime, sp, "encoding.base64_decode() invalid base64 char");
                uint32_t triple = (static_cast<uint32_t>(v0) << 18) | (static_cast<uint32_t>(v1) << 12) |
                                  (static_cast<uint32_t>(v2) << 6) | static_cast<uint32_t>(v3);
                out.push_back(static_cast<uint8_t>((triple >> 16) & 0xFF));
                if (!pad2) out.push_back(static_cast<uint8_t>((triple >> 8) & 0xFF));
                if (!pad3) out.push_back(static_cast<uint8_t>(triple & 0xFF));
            }
            return bytesToValue(out);
        });
        addFn(mod, "hex_encode", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            static const char kHex[] = "0123456789abcdef";
            auto in = extractBytes(args[0], "encoding.hex_encode", sp);
            std::string out;
            out.reserve(in.size() * 2);
            for (uint8_t b : in) {
                out.push_back(kHex[(b >> 4) & 0xF]);
                out.push_back(kHex[b & 0xF]);
            }
            return Value(out);
        });
        addFn(mod, "hex_decode", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "encoding.hex_decode() expects a string");
            const std::string& s = args[0].asString();
            if (s.size() % 2 != 0) throw DragonError(ErrorCategory::Runtime, sp, "encoding.hex_decode() odd hex length");
            if (s.size() > kMaxBytesLen * 2) throw DragonError(ErrorCategory::Runtime, sp, "encoding.hex_decode() input too large");
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            std::vector<uint8_t> out;
            out.reserve(s.size() / 2);
            for (size_t i = 0; i < s.size(); i += 2) {
                int hi = hexVal(s[i]), lo = hexVal(s[i + 1]);
                if (hi < 0 || lo < 0) throw DragonError(ErrorCategory::Runtime, sp, "encoding.hex_decode() invalid hex character");
                out.push_back(static_cast<uint8_t>((hi << 4) | lo));
            }
            return bytesToValue(out);
        });
        addFn(mod, "url_encode", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            static const char kHex[] = "0123456789ABCDEF";
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "encoding.url_encode() expects a string");
            const std::string& s = args[0].asString();
            if (s.size() > kMaxBytesLen) throw DragonError(ErrorCategory::Runtime, sp, "encoding.url_encode() input too large");
            std::string out;
            out.reserve(s.size());
            for (unsigned char c : s) {
                if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '-' || c == '_' || c == '.' || c == '~') {
                    out.push_back(static_cast<char>(c));
                } else {
                    out.push_back('%');
                    out.push_back(kHex[(c >> 4) & 0xF]);
                    out.push_back(kHex[c & 0xF]);
                }
            }
            return Value(out);
        });
        addFn(mod, "url_decode", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "encoding.url_decode() expects a string");
            const std::string& s = args[0].asString();
            if (s.size() > kMaxBytesLen * 3) throw DragonError(ErrorCategory::Runtime, sp, "encoding.url_decode() input too large");
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            std::string out;
            out.reserve(s.size());
            for (size_t i = 0; i < s.size(); ++i) {
                if (s[i] == '%') {
                    if (i + 2 >= s.size()) throw DragonError(ErrorCategory::Runtime, sp, "encoding.url_decode() truncated '%'");
                    int hi = hexVal(s[i + 1]), lo = hexVal(s[i + 2]);
                    if (hi < 0 || lo < 0) throw DragonError(ErrorCategory::Runtime, sp, "encoding.url_decode() invalid '%XX'");
                    out.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                } else {
                    out.push_back(s[i]);
                }
            }
            return Value(out);
        });
        return true;
    }

    if (name == "std/csv") {
        auto getDelim = [](const std::vector<Value>& args, size_t idx, const char* fn, const SourceSpan& sp) -> char {
            if (args.size() <= idx) return ',';
            if (!args[idx].isString() || args[idx].asString().size() != 1) {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fn) + "() delimiter must be a 1-char string");
            }
            char d = args[idx].asString()[0];
            if (d == '"' || d == '\n' || d == '\r') {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fn) + "() invalid CSV delimiter");
            }
            return d;
        };
        auto parseCsvRows = [](const std::string& text, char delim, const SourceSpan& sp) -> ListPtr {
            if (text.size() > kMaxCsvBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "csv.parse() input exceeds 16 MiB limit");
            }
            auto rows = std::make_shared<std::vector<Value>>();
            if (text.empty()) return rows;

            auto curRow = std::make_shared<std::vector<Value>>();
            std::string field;
            bool inQuotes = false;
            bool fieldQuoted = false;
            bool afterQuote = false;

            auto finishField = [&]() {
                if (curRow->size() >= kMaxCsvCols) {
                    throw DragonError(ErrorCategory::Runtime, sp, "csv.parse() exceeded 1000-column limit");
                }
                curRow->push_back(Value(field));
                field.clear();
                fieldQuoted = false;
                afterQuote = false;
            };
            auto finishRow = [&]() {
                if (rows->size() >= kMaxCsvRows) {
                    throw DragonError(ErrorCategory::Runtime, sp, "csv.parse() exceeded 100000-row limit");
                }
                rows->push_back(Value(curRow));
                curRow = std::make_shared<std::vector<Value>>();
            };

            for (size_t i = 0; i < text.size(); ++i) {
                char c = text[i];
                if (inQuotes) {
                    if (c == '"') {
                        if (i + 1 < text.size() && text[i + 1] == '"') {
                            field.push_back('"');
                            i++;
                        } else {
                            inQuotes = false;
                            afterQuote = true;
                        }
                    } else {
                        field.push_back(c);
                    }
                } else {
                    if (afterQuote) {
                        if (c == delim) {
                            finishField();
                        } else if (c == '\r') {
                            if (i + 1 < text.size() && text[i + 1] == '\n') i++;
                            finishField();
                            finishRow();
                        } else if (c == '\n') {
                            finishField();
                            finishRow();
                        } else {
                            throw DragonError(ErrorCategory::Runtime, sp, "csv.parse() unexpected character after closing quote");
                        }
                    } else if (c == '"' && field.empty() && !fieldQuoted) {
                        inQuotes = true;
                        fieldQuoted = true;
                    } else if (c == '"') {
                        throw DragonError(ErrorCategory::Runtime, sp, "csv.parse() unexpected quote in unquoted field");
                    } else if (c == delim) {
                        finishField();
                    } else if (c == '\r') {
                        if (i + 1 < text.size() && text[i + 1] == '\n') i++;
                        finishField();
                        finishRow();
                    } else if (c == '\n') {
                        finishField();
                        finishRow();
                    } else {
                        field.push_back(c);
                    }
                }
            }
            if (inQuotes) {
                throw DragonError(ErrorCategory::Runtime, sp, "csv.parse() unterminated quoted field");
            }
            if (!field.empty() || fieldQuoted || afterQuote || !curRow->empty() ||
                (!text.empty() && text.back() == delim)) {
                finishField();
                finishRow();
            }
            return rows;
        };

        addFn(mod, "parse", 1, 2, [getDelim, parseCsvRows](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "csv.parse() expects a string");
            char delim = getDelim(args, 1, "csv.parse", sp);
            return Value(parseCsvRows(args[0].asString(), delim, sp));
        });
        addFn(mod, "parse_with_headers", 1, 2, [getDelim, parseCsvRows](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "csv.parse_with_headers() expects a string");
            char delim = getDelim(args, 1, "csv.parse_with_headers", sp);
            ListPtr rows = parseCsvRows(args[0].asString(), delim, sp);
            if (rows->empty()) {
                throw DragonError(ErrorCategory::Runtime, sp, "csv.parse_with_headers() requires a header row");
            }
            const auto& hdrRow = *(*rows)[0].asList();
            auto out = std::make_shared<std::vector<Value>>();
            for (size_t r = 1; r < rows->size(); ++r) {
                const auto& row = *(*rows)[r].asList();
                if (row.size() != hdrRow.size()) {
                    throw DragonError(ErrorCategory::Runtime, sp, "csv.parse_with_headers() row column count mismatch");
                }
                auto m = std::make_shared<MapData>();
                for (size_t c = 0; c < hdrRow.size(); ++c) {
                    m->entries[hdrRow[c].asString()] = row[c];
                }
                out->push_back(Value(m));
            }
            return Value(out);
        });
        addFn(mod, "stringify", 1, 2, [getDelim](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList()) throw DragonError(ErrorCategory::Runtime, sp, "csv.stringify() expects a list of rows");
            char delim = getDelim(args, 1, "csv.stringify", sp);
            const auto& rows = *args[0].asList();
            if (rows.size() > kMaxCsvRows) {
                throw DragonError(ErrorCategory::Runtime, sp, "csv.stringify() exceeded 100000-row limit");
            }
            std::ostringstream oss;
            size_t outLen = 0;
            auto appendStr = [&](const std::string& chunk) {
                if (outLen + chunk.size() > kMaxCsvBytes) {
                    throw DragonError(ErrorCategory::Runtime, sp, "csv.stringify() output exceeds 16 MiB limit");
                }
                oss << chunk;
                outLen += chunk.size();
            };
            auto appendChar = [&](char ch) {
                if (outLen + 1 > kMaxCsvBytes) {
                    throw DragonError(ErrorCategory::Runtime, sp, "csv.stringify() output exceeds 16 MiB limit");
                }
                oss << ch;
                outLen += 1;
            };
            for (size_t r = 0; r < rows.size(); ++r) {
                if (!rows[r].isList()) throw DragonError(ErrorCategory::Runtime, sp, "csv.stringify() each row must be a list");
                const auto& row = *rows[r].asList();
                if (row.size() > kMaxCsvCols) {
                    throw DragonError(ErrorCategory::Runtime, sp, "csv.stringify() exceeded 1000-column limit");
                }
                for (size_t c = 0; c < row.size(); ++c) {
                    if (c > 0) appendChar(delim);
                    std::string s = row[c].isString() ? row[c].asString() : row[c].toString();
                    bool needQuote = s.find(delim) != std::string::npos ||
                                     s.find('"') != std::string::npos ||
                                     s.find('\n') != std::string::npos ||
                                     s.find('\r') != std::string::npos;
                    if (needQuote) {
                        appendChar('"');
                        for (char ch : s) {
                            if (ch == '"') appendStr("\"\"");
                            else appendChar(ch);
                        }
                        appendChar('"');
                    } else {
                        appendStr(s);
                    }
                }
                if (r + 1 < rows.size()) appendChar('\n');
            }
            return Value(oss.str());
        });
        return true;
    }

    if (name == "std/regex") {
        addFn(mod, "is_match", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "regex.is_match() expects (string, string)");
            }
            ThompsonRegex re(args[0].asString(), sp);
            size_t s = 0, e = 0;
            return Value(re.findNext(args[1].asString(), 0, s, e));
        });
        addFn(mod, "find", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "regex.find() expects (string, string)");
            }
            ThompsonRegex re(args[0].asString(), sp);
            size_t s = 0, e = 0;
            if (!re.findNext(args[1].asString(), 0, s, e)) return Value();
            auto m = std::make_shared<MapData>();
            m->entries[std::string("match")] = Value(args[1].asString().substr(s, e - s));
            m->entries[std::string("start")] = Value(static_cast<int64_t>(s));
            m->entries[std::string("end")] = Value(static_cast<int64_t>(e));
            return Value(m);
        });
        addFn(mod, "find_all", 2, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "regex.find_all() expects (string, string[, int])");
            }
            size_t maxM = kMaxRegexMatches;
            if (args.size() == 3) {
                if (!args[2].isInt() || args[2].asInt() < 0) {
                    throw DragonError(ErrorCategory::Runtime, sp, "regex.find_all() max_matches must be non-negative int");
                }
                maxM = std::min<size_t>(kMaxRegexMatches, static_cast<size_t>(args[2].asInt()));
            }
            ThompsonRegex re(args[0].asString(), sp);
            const std::string& text = args[1].asString();
            auto res = std::make_shared<std::vector<Value>>();
            size_t pos = 0;
            while (pos <= text.size() && res->size() < maxM) {
                size_t s = 0, e = 0;
                if (!re.findNext(text, pos, s, e)) break;
                res->push_back(Value(text.substr(s, e - s)));
                pos = (e > s) ? e : (s + 1);
            }
            return Value(res);
        });
        addFn(mod, "replace", 3, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString() || !args[2].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "regex.replace() expects (string, string, string)");
            }
            ThompsonRegex re(args[0].asString(), sp);
            const std::string& text = args[1].asString();
            const std::string& repl = args[2].asString();
            std::ostringstream out;
            size_t outLen = 0;
            size_t pos = 0;
            size_t count = 0;
            auto appendSlice = [&](size_t off, size_t len) {
                if (outLen + len > kMaxRegexOutputLen) {
                    throw DragonError(ErrorCategory::Runtime, sp, "regex.replace() output exceeds 16 MiB limit");
                }
                out.write(text.data() + off, static_cast<std::streamsize>(len));
                outLen += len;
            };
            while (pos <= text.size() && count < kMaxRegexMatches) {
                size_t s = 0, e = 0;
                if (!re.findNext(text, pos, s, e)) break;
                appendSlice(pos, s - pos);
                if (outLen + repl.size() > kMaxRegexOutputLen) {
                    throw DragonError(ErrorCategory::Runtime, sp, "regex.replace() output exceeds 16 MiB limit");
                }
                out << repl;
                outLen += repl.size();
                count++;
                if (e == s) {
                    if (s < text.size()) appendSlice(s, 1);
                    pos = s + 1;
                } else {
                    pos = e;
                }
            }
            if (pos < text.size()) appendSlice(pos, text.size() - pos);
            return Value(out.str());
        });
        addFn(mod, "split", 2, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "regex.split() expects (string, string[, int])");
            }
            size_t maxS = kMaxRegexMatches;
            if (args.size() == 3) {
                if (!args[2].isInt() || args[2].asInt() < 0) {
                    throw DragonError(ErrorCategory::Runtime, sp, "regex.split() max_splits must be non-negative int");
                }
                maxS = std::min<size_t>(kMaxRegexMatches, static_cast<size_t>(args[2].asInt()));
            }
            ThompsonRegex re(args[0].asString(), sp);
            const std::string& text = args[1].asString();
            auto res = std::make_shared<std::vector<Value>>();
            size_t pos = 0;
            size_t splits = 0;
            while (pos <= text.size() && splits < maxS) {
                size_t s = 0, e = 0;
                if (!re.findNext(text, pos, s, e)) break;
                if (e == s) {
                    if (s < text.size()) {
                        res->push_back(Value(text.substr(pos, s - pos)));
                        splits++;
                        pos = s + 1;
                    } else {
                        break;
                    }
                } else {
                    res->push_back(Value(text.substr(pos, s - pos)));
                    splits++;
                    pos = e;
                }
            }
            res->push_back(Value(pos <= text.size() ? text.substr(pos) : std::string()));
            return Value(res);
        });
        return true;
    }

    if (name == "std/statistics") {
        addFn(mod, "count", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList()) throw DragonError(ErrorCategory::Runtime, sp, "statistics.count() expects a list");
            return Value(static_cast<int64_t>(args[0].asList()->size()));
        });
        addFn(mod, "sum", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.sum", sp);
            double s = 0.0;
            for (double x : xs) s += x;
            if (!std::isfinite(s)) throw DragonError(ErrorCategory::Runtime, sp, "statistics.sum() overflow");
            return Value(s);
        });
        addFn(mod, "mean", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.mean", sp);
            double mean = 0.0;
            welfordM2(xs, mean);
            return Value(mean);
        });
        addFn(mod, "median", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.median", sp);
            std::sort(xs.begin(), xs.end());
            size_t n = xs.size();
            if (n % 2 == 1) return Value(xs[n / 2]);
            return Value((xs[n / 2 - 1] + xs[n / 2]) * 0.5);
        });
        addFn(mod, "min", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.min", sp);
            return Value(*std::min_element(xs.begin(), xs.end()));
        });
        addFn(mod, "max", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.max", sp);
            return Value(*std::max_element(xs.begin(), xs.end()));
        });
        addFn(mod, "variance", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.variance", sp);
            double mean = 0.0;
            double m2 = welfordM2(xs, mean);
            double var = m2 / static_cast<double>(xs.size());
            if (!std::isfinite(var)) throw DragonError(ErrorCategory::Runtime, sp, "statistics.variance() overflow");
            return Value(var);
        });
        addFn(mod, "sample_variance", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.sample_variance", sp);
            if (xs.size() < 2) throw DragonError(ErrorCategory::Runtime, sp, "statistics.sample_variance() requires at least 2 elements");
            double mean = 0.0;
            double m2 = welfordM2(xs, mean);
            double var = m2 / static_cast<double>(xs.size() - 1);
            if (!std::isfinite(var)) throw DragonError(ErrorCategory::Runtime, sp, "statistics.sample_variance() overflow");
            return Value(var);
        });
        addFn(mod, "stddev", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.stddev", sp);
            double mean = 0.0;
            double m2 = welfordM2(xs, mean);
            double sd = std::sqrt(m2 / static_cast<double>(xs.size()));
            if (!std::isfinite(sd)) throw DragonError(ErrorCategory::Runtime, sp, "statistics.stddev() overflow");
            return Value(sd);
        });
        addFn(mod, "sample_stddev", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.sample_stddev", sp);
            if (xs.size() < 2) throw DragonError(ErrorCategory::Runtime, sp, "statistics.sample_stddev() requires at least 2 elements");
            double mean = 0.0;
            double m2 = welfordM2(xs, mean);
            double sd = std::sqrt(m2 / static_cast<double>(xs.size() - 1));
            if (!std::isfinite(sd)) throw DragonError(ErrorCategory::Runtime, sp, "statistics.sample_stddev() overflow");
            return Value(sd);
        });
        addFn(mod, "percentile", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto xs = extractNumericList(args[0], "statistics.percentile", sp);
            if (!args[1].isNumber()) throw DragonError(ErrorCategory::Runtime, sp, "statistics.percentile() p must be a number");
            double p = args[1].toDouble();
            if (!std::isfinite(p) || p < 0.0 || p > 100.0) {
                throw DragonError(ErrorCategory::Runtime, sp, "statistics.percentile() p must be in 0..100");
            }
            std::sort(xs.begin(), xs.end());
            if (xs.size() == 1) return Value(xs[0]);
            double rank = (p / 100.0) * static_cast<double>(xs.size() - 1);
            size_t lo = static_cast<size_t>(std::floor(rank));
            size_t hi = static_cast<size_t>(std::ceil(rank));
            double frac = rank - static_cast<double>(lo);
            return Value(xs[lo] + frac * (xs[hi] - xs[lo]));
        });
        return true;
    }

    return false;
}

} // namespace dragon
