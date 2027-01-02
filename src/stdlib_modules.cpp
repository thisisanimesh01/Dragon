#include "stdlib_modules.h"

#include "interpreter.h"
#include "module_loader.h"
#include "stdlib_data.h"
#include "stdlib_system.h"
#include "stdlib_concurrency.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <sstream>
#include <unordered_set>

namespace fs = std::filesystem;

namespace dragon {

namespace {

void addBuiltin(const ModulePtr& mod,
                const std::string& name,
                size_t minArity,
                size_t maxArity,
                BuiltinFunction::NativeFn fn) {
    mod->exports[name] = Value(std::make_shared<BuiltinFunction>(name, minArity, maxArity, std::move(fn)));
}

void copyGlobal(const Interpreter& interp, const ModulePtr& mod, const std::string& name) {
    SourceSpan sp{"<stdlib>", 1, 1, 0, 0};
    mod->exports[name] = interp.globals()->get(name, sp);
}

double needNum(const Value& v, const char* fn, const SourceSpan& span) {
    if (!v.isNumber()) {
        throw DragonError(ErrorCategory::Runtime, span,
                          std::string(fn) + "() expects a numeric argument, got " + v.typeName());
    }
    return v.toDouble();
}

// ---------------- JSON Parser & Serializer ----------------

class JsonParser {
public:
    JsonParser(const std::string& s, const SourceSpan& span)
        : s_(s), span_(span) {}

    Value parse() {
        skipWs();
        Value v = parseValue(0);
        skipWs();
        if (pos_ != s_.size()) {
            throw DragonError(ErrorCategory::Runtime, span_, "Unexpected trailing characters in JSON");
        }
        return v;
    }

private:
    const std::string& s_;
    const SourceSpan& span_;
    size_t pos_ = 0;

    void skipWs() {
        while (pos_ < s_.size() &&
               (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) {
            pos_++;
        }
    }

    Value parseValue(int depth) {
        if (depth > 128) {
            throw DragonError(ErrorCategory::Runtime, span_, "JSON nesting depth exceeded (128)");
        }
        skipWs();
        if (pos_ >= s_.size()) {
            throw DragonError(ErrorCategory::Runtime, span_, "Unexpected end of JSON input");
        }
        char c = s_[pos_];
        if (c == 'n') return parseLiteral("null", Value());
        if (c == 't') return parseLiteral("true", Value(true));
        if (c == 'f') return parseLiteral("false", Value(false));
        if (c == '"') return Value(parseString());
        if (c == '[') return parseArray(depth + 1);
        if (c == '{') return parseObject(depth + 1);
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
        throw DragonError(ErrorCategory::Runtime, span_, std::string("Unexpected JSON character '") + c + "'");
    }

    Value parseLiteral(const char* lit, Value val) {
        size_t len = std::char_traits<char>::length(lit);
        if (s_.compare(pos_, len, lit) != 0) {
            throw DragonError(ErrorCategory::Runtime, span_, std::string("Invalid JSON literal, expected ") + lit);
        }
        pos_ += len;
        return val;
    }

    std::string parseString() {
        pos_++; // '"'
        std::string out;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) {
                throw DragonError(ErrorCategory::Runtime, span_, "Unescaped control character in JSON string");
            }
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    throw DragonError(ErrorCategory::Runtime, span_, "Unterminated escape in JSON string");
                }
                char esc = s_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > s_.size()) {
                            throw DragonError(ErrorCategory::Runtime, span_, "Invalid \\u escape in JSON");
                        }
                        uint32_t cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = s_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                            else throw DragonError(ErrorCategory::Runtime, span_, "Invalid hex in JSON \\u escape");
                        }
                        if (cp <= 0x7F) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp <= 0x7FF) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default:
                        throw DragonError(ErrorCategory::Runtime, span_, "Invalid escape in JSON string");
                }
            } else {
                out.push_back(c);
            }
        }
        throw DragonError(ErrorCategory::Runtime, span_, "Unterminated JSON string");
    }

    Value parseNumber() {
        size_t start = pos_;
        bool isFloat = false;
        if (s_[pos_] == '-') pos_++;
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            throw DragonError(ErrorCategory::Runtime, span_, "Invalid JSON number");
        }
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) pos_++;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            isFloat = true;
            pos_++;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                throw DragonError(ErrorCategory::Runtime, span_, "Invalid JSON number fraction");
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) pos_++;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            isFloat = true;
            pos_++;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) pos_++;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                throw DragonError(ErrorCategory::Runtime, span_, "Invalid JSON exponent");
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) pos_++;
        }
        std::string numStr = s_.substr(start, pos_ - start);
        try {
            if (!isFloat) {
                return Value(static_cast<int64_t>(std::stoll(numStr)));
            }
            return Value(std::stod(numStr));
        } catch (...) {
            throw DragonError(ErrorCategory::Runtime, span_, "JSON number out of range");
        }
    }

    Value parseArray(int depth) {
        pos_++; // '['
        auto arr = std::make_shared<std::vector<Value>>();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            pos_++;
            return Value(arr);
        }
        while (true) {
            arr->push_back(parseValue(depth));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                pos_++;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                pos_++;
                return Value(arr);
            }
            throw DragonError(ErrorCategory::Runtime, span_, "Expected ',' or ']' in JSON array");
        }
    }

    Value parseObject(int depth) {
        pos_++; // '{'
        auto m = std::make_shared<MapData>();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            pos_++;
            return Value(m);
        }
        while (true) {
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != '"') {
                throw DragonError(ErrorCategory::Runtime, span_, "Expected string key in JSON object");
            }
            std::string key = parseString();
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                throw DragonError(ErrorCategory::Runtime, span_, "Expected ':' after JSON key");
            }
            pos_++;
            m->entries[key] = parseValue(depth);
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                pos_++;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                pos_++;
                return Value(m);
            }
            throw DragonError(ErrorCategory::Runtime, span_, "Expected ',' or '}' in JSON object");
        }
    }
};

void jsonStringifyImpl(const Value& v, std::ostringstream& oss, int depth,
                       std::unordered_set<const void*>& visiting, const SourceSpan& span) {
    if (depth > 128) {
        throw DragonError(ErrorCategory::Runtime, span, "JSON stringify depth exceeded (128)");
    }
    if (v.isNull()) {
        oss << "null";
    } else if (v.isBool()) {
        oss << (v.asBool() ? "true" : "false");
    } else if (v.isInt()) {
        oss << v.asInt();
    } else if (v.isFloat()) {
        double d = v.asFloat();
        if (std::isnan(d) || std::isinf(d)) {
            oss << "null";
        } else {
            oss << d;
        }
    } else if (v.isString()) {
        oss << '"';
        for (char c : v.asString()) {
            switch (c) {
                case '"': oss << "\\\""; break;
                case '\\': oss << "\\\\"; break;
                case '\b': oss << "\\b"; break;
                case '\f': oss << "\\f"; break;
                case '\n': oss << "\\n"; break;
                case '\r': oss << "\\r"; break;
                case '\t': oss << "\\t"; break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                        oss << buf;
                    } else {
                        oss << c;
                    }
                    break;
            }
        }
        oss << '"';
    } else if (v.isList()) {
        const void* ptr = v.asList().get();
        if (!visiting.insert(ptr).second) {
            throw DragonError(ErrorCategory::Runtime, span, "Cannot serialize cyclic list to JSON");
        }
        oss << '[';
        const auto& vec = *v.asList();
        for (size_t i = 0; i < vec.size(); ++i) {
            if (i > 0) oss << ',';
            jsonStringifyImpl(vec[i], oss, depth + 1, visiting, span);
        }
        oss << ']';
        visiting.erase(ptr);
    } else if (v.isMap()) {
        const void* ptr = v.asMap().get();
        if (!visiting.insert(ptr).second) {
            throw DragonError(ErrorCategory::Runtime, span, "Cannot serialize cyclic map to JSON");
        }
        oss << '{';
        bool first = true;
        for (const auto& kv : v.asMap()->entries) {
            if (!first) oss << ',';
            first = false;
            Value k = mapKeyToValue(kv.first);
            std::string keyStr = k.isString() ? k.asString() : k.toString();
            jsonStringifyImpl(Value(keyStr), oss, depth + 1, visiting, span);
            oss << ':';
            jsonStringifyImpl(kv.second, oss, depth + 1, visiting, span);
        }
        oss << '}';
        visiting.erase(ptr);
    } else {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Cannot serialize value of type '" + v.typeName() + "' to JSON");
    }
}

std::mt19937_64& globalRng() {
    thread_local std::mt19937_64 rng(0x5A17D2A901ULL);
    return rng;
}

} // namespace

ModulePtr createStdlibModule(Interpreter& interpreter,
                             const std::string& name,
                             const SourceSpan& span) {
    auto mod = std::make_shared<ModuleData>();
    mod->name = ModuleLoader::defaultAliasFor(name);
    mod->canonicalPath = name;
    if (populateDataStdlibModule(interpreter, name, mod, span)) {
        return mod;
    }
    if (populateSystemStdlibModule(interpreter, name, mod, span)) {
        return mod;
    }
    if (populateConcurrencyStdlibModule(interpreter, name, mod, span)) {
        return mod;
    }

    if (name == "std/math") {
        mod->exports["PI"] = Value(3.14159265358979323846);
        mod->exports["E"] = Value(2.71828182845904523536);
        copyGlobal(interpreter, mod, "abs");
        copyGlobal(interpreter, mod, "min");
        copyGlobal(interpreter, mod, "max");
        copyGlobal(interpreter, mod, "sqrt");
        copyGlobal(interpreter, mod, "pow");
        copyGlobal(interpreter, mod, "floor");
        copyGlobal(interpreter, mod, "ceil");
        addBuiltin(mod, "round", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (args[0].isInt()) return args[0];
            double x = needNum(args[0], "round", sp);
            if (!std::isfinite(x)) {
                throw DragonError(ErrorCategory::Runtime, sp, "round() requires a finite number");
            }
            double r = std::round(x);
            if (r < -9223372036854775808.0 || r >= 9223372036854775808.0) {
                throw DragonError(ErrorCategory::Runtime, sp, "round() result out of 64-bit integer range");
            }
            return static_cast<int64_t>(r);
        });
        addBuiltin(mod, "sin", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            return Value(std::sin(needNum(args[0], "sin", sp)));
        });
        addBuiltin(mod, "cos", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            return Value(std::cos(needNum(args[0], "cos", sp)));
        });
        addBuiltin(mod, "tan", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            return Value(std::tan(needNum(args[0], "tan", sp)));
        });
        addBuiltin(mod, "log", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            double x = needNum(args[0], "log", sp);
            if (x <= 0.0) throw DragonError(ErrorCategory::Runtime, sp, "log() domain error");
            return Value(std::log(x));
        });
        addBuiltin(mod, "clamp", 3, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            for (const auto& a : args) {
                if (!a.isNumber()) throw DragonError(ErrorCategory::Runtime, sp, "clamp() expects numbers");
            }
            bool u = false;
            if (compareNumbers(args[0], args[1], u) < 0) return args[1];
            if (compareNumbers(args[0], args[2], u) > 0) return args[2];
            return args[0];
        });
        addBuiltin(mod, "exp", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            return std::exp(needNum(args[0], "exp", sp));
        });
        addBuiltin(mod, "gcd", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "gcd() expects two integers");
            }
            int64_t a = args[0].asInt();
            int64_t b = args[1].asInt();
            if (a == std::numeric_limits<int64_t>::min() &&
                (b == 0 || b == std::numeric_limits<int64_t>::min())) {
                throw DragonError(ErrorCategory::Runtime, sp, "gcd() integer overflow");
            }
            return std::gcd(a, b);
        });
        addBuiltin(mod, "lcm", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "lcm() expects two integers");
            }
            int64_t a = args[0].asInt();
            int64_t b = args[1].asInt();
            if (a == 0 || b == 0) return int64_t(0);
            if (a == std::numeric_limits<int64_t>::min() || b == std::numeric_limits<int64_t>::min()) {
                throw DragonError(ErrorCategory::Runtime, sp, "lcm() integer overflow");
            }
            int64_t ua = a < 0 ? -a : a;
            int64_t ub = b < 0 ? -b : b;
            int64_t g = std::gcd(ua, ub);
            int64_t div = ua / g;
            if (div > std::numeric_limits<int64_t>::max() / ub) {
                throw DragonError(ErrorCategory::Runtime, sp, "lcm() integer overflow");
            }
            return div * ub;
        });
        return mod;
    }

    if (name == "std/strings") {
        for (const char* fn : {"len", "utf8_len", "utf8_at", "utf8_slice", "chars",
                               "upper", "lower", "trim", "split", "join"}) {
            copyGlobal(interpreter, mod, fn);
        }
        addBuiltin(mod, "starts_with", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "starts_with() expects (string, string)");
            }
            const auto& s = args[0].asString();
            const auto& p = args[1].asString();
            return Value(s.size() >= p.size() && s.compare(0, p.size(), p) == 0);
        });
        addBuiltin(mod, "ends_with", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "ends_with() expects (string, string)");
            }
            const auto& s = args[0].asString();
            const auto& suf = args[1].asString();
            return Value(s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0);
        });
        addBuiltin(mod, "replace", 3, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString() || !args[2].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "replace() expects (string, string, string)");
            }
            std::string s = args[0].asString();
            const std::string& from = args[1].asString();
            const std::string& to = args[2].asString();
            if (from.empty()) return Value(s);
            size_t pos = 0;
            while ((pos = s.find(from, pos)) != std::string::npos) {
                s.replace(pos, from.size(), to);
                pos += to.size();
            }
            return Value(s);
        });
        addBuiltin(mod, "find", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "find() expects (string, string)");
            }
            size_t pos = args[0].asString().find(args[1].asString());
            return Value(pos == std::string::npos ? int64_t(-1) : static_cast<int64_t>(pos));
        });
        addBuiltin(mod, "repeat", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "repeat() expects (string, int)");
            }
            int64_t count = args[1].asInt();
            if (count < 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "repeat() count must be non-negative");
            }
            const std::string& s = args[0].asString();
            constexpr size_t kMaxRepeatBytes = 16 * 1024 * 1024;
            if (count > 0 && !s.empty() && static_cast<size_t>(count) > kMaxRepeatBytes / s.size()) {
                throw DragonError(ErrorCategory::Runtime, sp, "repeat() result exceeds maximum string size");
            }
            std::string out;
            out.reserve(s.size() * static_cast<size_t>(count));
            for (int64_t i = 0; i < count; ++i) out += s;
            return Value(std::move(out));
        });
        addBuiltin(mod, "pad_left", 2, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "pad_left() expects (string, int, [string])");
            }
            int64_t width = args[1].asInt();
            std::string fill = " ";
            if (args.size() == 3) {
                if (!args[2].isString() || args[2].asString().empty()) {
                    throw DragonError(ErrorCategory::Runtime, sp, "pad_left() fill must be a non-empty string");
                }
                fill = args[2].asString();
            }
            const std::string& s = args[0].asString();
            if (width <= 0 || s.size() >= static_cast<size_t>(width)) return args[0];
            constexpr size_t kMaxPadBytes = 16 * 1024 * 1024;
            if (static_cast<size_t>(width) > kMaxPadBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "pad_left() width exceeds maximum string size");
            }
            size_t needed = static_cast<size_t>(width) - s.size();
            std::string pad;
            pad.reserve(needed);
            while (pad.size() < needed) {
                size_t rem = needed - pad.size();
                pad.append(fill, 0, std::min(rem, fill.size()));
            }
            return Value(pad + s);
        });
        addBuiltin(mod, "pad_right", 2, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "pad_right() expects (string, int, [string])");
            }
            int64_t width = args[1].asInt();
            std::string fill = " ";
            if (args.size() == 3) {
                if (!args[2].isString() || args[2].asString().empty()) {
                    throw DragonError(ErrorCategory::Runtime, sp, "pad_right() fill must be a non-empty string");
                }
                fill = args[2].asString();
            }
            const std::string& s = args[0].asString();
            if (width <= 0 || s.size() >= static_cast<size_t>(width)) return args[0];
            constexpr size_t kMaxPadBytes = 16 * 1024 * 1024;
            if (static_cast<size_t>(width) > kMaxPadBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "pad_right() width exceeds maximum string size");
            }
            size_t needed = static_cast<size_t>(width) - s.size();
            std::string out = s;
            out.reserve(static_cast<size_t>(width));
            while (out.size() < static_cast<size_t>(width)) {
                size_t rem = static_cast<size_t>(width) - out.size();
                out.append(fill, 0, std::min(rem, fill.size()));
            }
            (void)needed;
            return Value(std::move(out));
        });
        addBuiltin(mod, "split_lines", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "split_lines() expects a string");
            }
            const std::string& s = args[0].asString();
            auto res = std::make_shared<std::vector<Value>>();
            size_t start = 0;
            for (size_t i = 0; i < s.size(); ++i) {
                if (s[i] == '\r' || s[i] == '\n') {
                    res->push_back(Value(s.substr(start, i - start)));
                    if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') {
                        ++i;
                    }
                    start = i + 1;
                }
            }
            if (start < s.size() || s.empty()) {
                if (!s.empty()) {
                    res->push_back(Value(s.substr(start)));
                }
            }
            return Value(res);
        });
        return mod;
    }

    if (name == "std/collections") {
        for (const char* fn : {"len", "push", "pop", "slice", "range", "keys", "values", "has", "del"}) {
            copyGlobal(interpreter, mod, fn);
        }
        addBuiltin(mod, "reverse", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList()) throw DragonError(ErrorCategory::Runtime, sp, "reverse() expects a list");
            auto res = std::make_shared<std::vector<Value>>(args[0].asList()->rbegin(), args[0].asList()->rend());
            return Value(res);
        });
        addBuiltin(mod, "sort", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList()) throw DragonError(ErrorCategory::Runtime, sp, "sort() expects a list");
            auto res = std::make_shared<std::vector<Value>>(*args[0].asList());
            std::stable_sort(res->begin(), res->end(), [&](const Value& a, const Value& b) {
                if (a.isNumber() && b.isNumber()) {
                    bool u = false;
                    int cmp = compareNumbers(a, b, u);
                    return !u && cmp < 0;
                }
                if (a.isString() && b.isString()) return a.asString() < b.asString();
                throw DragonError(ErrorCategory::Runtime, sp, "sort() elements must be comparable numbers or strings");
            });
            return Value(res);
        });
        addBuiltin(mod, "map", 2, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList() || !args[1].isCallable()) {
                throw DragonError(ErrorCategory::Runtime, sp, "map() expects (list, function)");
            }
            const auto& src = *args[0].asList();
            const auto& fn = args[1].asCallable();
            auto res = std::make_shared<std::vector<Value>>();
            res->reserve(src.size());
            for (const auto& item : src) {
                res->push_back(fn->call(interp, {item}, sp));
            }
            return Value(res);
        });
        addBuiltin(mod, "filter", 2, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList() || !args[1].isCallable()) {
                throw DragonError(ErrorCategory::Runtime, sp, "filter() expects (list, function)");
            }
            const auto& src = *args[0].asList();
            const auto& fn = args[1].asCallable();
            auto res = std::make_shared<std::vector<Value>>();
            for (const auto& item : src) {
                if (fn->call(interp, {item}, sp).isTruthy()) {
                    res->push_back(item);
                }
            }
            return Value(res);
        });
        addBuiltin(mod, "reduce", 3, 3, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList() || !args[1].isCallable()) {
                throw DragonError(ErrorCategory::Runtime, sp, "reduce() expects (list, function, initial)");
            }
            const auto& src = *args[0].asList();
            const auto& fn = args[1].asCallable();
            Value acc = args[2];
            for (const auto& item : src) {
                acc = fn->call(interp, {acc, item}, sp);
            }
            return acc;
        });
        addBuiltin(mod, "sort_by", 2, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList() || !args[1].isCallable()) {
                throw DragonError(ErrorCategory::Runtime, sp, "sort_by() expects (list, key_function)");
            }
            const auto& src = *args[0].asList();
            const auto& fn = args[1].asCallable();
            struct KeyItem {
                Value key;
                Value item;
            };
            std::vector<KeyItem> items;
            items.reserve(src.size());
            for (const auto& v : src) {
                items.push_back({fn->call(interp, {v}, sp), v});
            }
            std::stable_sort(items.begin(), items.end(), [&](const KeyItem& a, const KeyItem& b) {
                if (a.key.isNumber() && b.key.isNumber()) {
                    bool u = false;
                    int cmp = compareNumbers(a.key, b.key, u);
                    return !u && cmp < 0;
                }
                if (a.key.isString() && b.key.isString()) return a.key.asString() < b.key.asString();
                throw DragonError(ErrorCategory::Runtime, sp, "sort_by() keys must be comparable numbers or strings");
            });
            auto res = std::make_shared<std::vector<Value>>();
            res->reserve(items.size());
            for (auto& ki : items) res->push_back(std::move(ki.item));
            return Value(res);
        });
        addBuiltin(mod, "unique", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList()) {
                throw DragonError(ErrorCategory::Runtime, sp, "unique() expects a list");
            }
            auto res = std::make_shared<std::vector<Value>>();
            std::unordered_set<MapKey> seen;
            for (const auto& v : *args[0].asList()) {
                MapKey k;
                if (!toMapKey(v, k)) {
                    throw DragonError(ErrorCategory::Runtime, sp,
                                      "unique() elements must be hashable (null, int, bool, or string)");
                }
                if (seen.insert(std::move(k)).second) {
                    res->push_back(v);
                }
            }
            return Value(res);
        });
        addBuiltin(mod, "group_by", 2, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList() || !args[1].isCallable()) {
                throw DragonError(ErrorCategory::Runtime, sp, "group_by() expects (list, key_function)");
            }
            const auto& src = *args[0].asList();
            const auto& fn = args[1].asCallable();
            auto res = std::make_shared<MapData>();
            for (const auto& item : src) {
                Value k = fn->call(interp, {item}, sp);
                MapKey mk;
                if (!toMapKey(k, mk)) {
                    throw DragonError(ErrorCategory::Runtime, sp,
                                      "group_by() key must be hashable (null, int, bool, or string)");
                }
                auto it = res->entries.find(mk);
                if (it == res->entries.end()) {
                    auto bucket = std::make_shared<std::vector<Value>>();
                    bucket->push_back(item);
                    res->entries.emplace(std::move(mk), Value(bucket));
                } else {
                    it->second.asList()->push_back(item);
                }
            }
            return Value(res);
        });
        addBuiltin(mod, "frequencies", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isList()) {
                throw DragonError(ErrorCategory::Runtime, sp, "frequencies() expects a list");
            }
            auto res = std::make_shared<MapData>();
            for (const auto& item : *args[0].asList()) {
                MapKey mk;
                if (!toMapKey(item, mk)) {
                    throw DragonError(ErrorCategory::Runtime, sp,
                                      "frequencies() elements must be hashable (null, int, bool, or string)");
                }
                auto it = res->entries.find(mk);
                if (it == res->entries.end()) {
                    res->entries.emplace(std::move(mk), Value(int64_t(1)));
                } else {
                    it->second = Value(it->second.asInt() + 1);
                }
            }
            return Value(res);
        });
        return mod;
    }

    if (name == "std/json") {
        addBuiltin(mod, "parse", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "json.parse() expects a string");
            JsonParser p(args[0].asString(), sp);
            return p.parse();
        });
        addBuiltin(mod, "stringify", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            std::ostringstream oss;
            std::unordered_set<const void*> visiting;
            jsonStringifyImpl(args[0], oss, 0, visiting, sp);
            return Value(oss.str());
        });
        return mod;
    }

    if (name == "std/path") {
        addBuiltin(mod, "join", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "path.join() expects (string, string)");
            }
            return Value((fs::path(args[0].asString()) / fs::path(args[1].asString())).lexically_normal().string());
        });
        addBuiltin(mod, "basename", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "path.basename() expects a string");
            return Value(fs::path(args[0].asString()).filename().string());
        });
        addBuiltin(mod, "dirname", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "path.dirname() expects a string");
            return Value(fs::path(args[0].asString()).parent_path().string());
        });
        addBuiltin(mod, "ext", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "path.ext() expects a string");
            return Value(fs::path(args[0].asString()).extension().string());
        });
        addBuiltin(mod, "stem", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "path.stem() expects a string");
            return Value(fs::path(args[0].asString()).stem().string());
        });
        addBuiltin(mod, "normalize", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "path.normalize() expects a string");
            return Value(fs::path(args[0].asString()).lexically_normal().string());
        });
        addBuiltin(mod, "is_abs", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "path.is_abs() expects a string");
            return Value(fs::path(args[0].asString()).is_absolute());
        });
        addBuiltin(mod, "resolve", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "path.resolve() expects a string");
            std::error_code ec;
            fs::path canon = fs::weakly_canonical(fs::path(args[0].asString()), ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "path.resolve() failed: " + args[0].asString());
            if (!interp.moduleLoader().isPathAllowed(canon.string())) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "path.resolve() denied outside sandbox root: " + canon.string());
            }
            return Value(canon.string());
        });
        addBuiltin(mod, "relative", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "path.relative() expects (string, string)");
            }
            return Value(fs::path(args[0].asString()).lexically_relative(fs::path(args[1].asString())).string());
        });
        return mod;
    }

    if (name == "std/fs") {
        static constexpr size_t kMaxFsBytes = 16ULL * 1024ULL * 1024ULL;
        static constexpr size_t kMaxDirEntries = 10000;

        auto checkFsPath = [](Interpreter& interp, const std::string& p, bool needWrite, const SourceSpan& sp) -> std::string {
            const auto& perms = interp.config().permissions;
            if (!perms.allowFsRead) {
                throw DragonError(ErrorCategory::Runtime, sp, "Filesystem access denied (--deny-fs)");
            }
            if (needWrite && !perms.allowFsWrite) {
                throw DragonError(ErrorCategory::Runtime, sp, "Filesystem write denied (--read-only-fs)");
            }
            std::error_code ec;
            fs::path canon = fs::weakly_canonical(fs::path(p), ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "Invalid filesystem path: " + p);
            if (!interp.moduleLoader().isPathAllowed(canon.string())) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "Filesystem access denied outside sandbox root: " + canon.string());
            }
            return canon.string();
        };
        auto extractFsBytes = [](const Value& v, const char* fnName, const SourceSpan& sp) -> std::vector<uint8_t> {
            if (!v.isList()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() expects a byte list");
            const auto& vec = *v.asList();
            if (vec.size() > kMaxFsBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() exceeds 16 MiB limit");
            }
            std::vector<uint8_t> out;
            out.reserve(vec.size());
            for (const auto& el : vec) {
                if (!el.isInt() || el.asInt() < 0 || el.asInt() > 255) {
                    throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() byte values must be ints in 0..255");
                }
                out.push_back(static_cast<uint8_t>(el.asInt()));
            }
            return out;
        };

        addBuiltin(mod, "read_text", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.read_text() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::ifstream f(p, std::ios::binary | std::ios::ate);
            if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "Could not open file: " + p);
            std::streamsize sz = f.tellg();
            if (sz < 0 || static_cast<size_t>(sz) > kMaxFsBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "fs.read_text() file exceeds 16 MiB limit: " + p);
            }
            f.seekg(0, std::ios::beg);
            std::string out(static_cast<size_t>(sz), '\0');
            if (sz > 0 && !f.read(&out[0], sz)) {
                throw DragonError(ErrorCategory::Runtime, sp, "Failed to read file: " + p);
            }
            return Value(std::move(out));
        });
        addBuiltin(mod, "write_text", 2, 2, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "fs.write_text() expects (string, string)");
            }
            if (args[1].asString().size() > kMaxFsBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "fs.write_text() exceeds 16 MiB limit");
            }
            std::string p = checkFsPath(interp, args[0].asString(), true, sp);
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "Could not write file: " + p);
            f.write(args[1].asString().data(), static_cast<std::streamsize>(args[1].asString().size()));
            if (!f.good()) throw DragonError(ErrorCategory::Runtime, sp, "Failed writing file: " + p);
            return Value(true);
        });
        addBuiltin(mod, "read_bytes", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.read_bytes() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::ifstream f(p, std::ios::binary | std::ios::ate);
            if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "Could not open file: " + p);
            std::streamsize sz = f.tellg();
            if (sz < 0 || static_cast<size_t>(sz) > kMaxFsBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "fs.read_bytes() file exceeds 16 MiB limit: " + p);
            }
            f.seekg(0, std::ios::beg);
            std::vector<uint8_t> buf(static_cast<size_t>(sz));
            if (sz > 0 && !f.read(reinterpret_cast<char*>(buf.data()), sz)) {
                throw DragonError(ErrorCategory::Runtime, sp, "Failed to read file: " + p);
            }
            auto list = std::make_shared<std::vector<Value>>();
            list->reserve(buf.size());
            for (uint8_t b : buf) list->push_back(Value(static_cast<int64_t>(b)));
            return Value(list);
        });
        addBuiltin(mod, "write_bytes", 2, 2, [checkFsPath, extractFsBytes](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.write_bytes() expects (string, list<int>)");
            auto bytes = extractFsBytes(args[1], "fs.write_bytes", sp);
            std::string p = checkFsPath(interp, args[0].asString(), true, sp);
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "Could not write file: " + p);
            if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!f.good()) throw DragonError(ErrorCategory::Runtime, sp, "Failed writing file: " + p);
            return Value(true);
        });
        addBuiltin(mod, "write_atomic", 2, 2, [checkFsPath, extractFsBytes](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.write_atomic() expects (string, string|list<int>)");
            std::vector<uint8_t> bytes;
            if (args[1].isString()) {
                if (args[1].asString().size() > kMaxFsBytes) {
                    throw DragonError(ErrorCategory::Runtime, sp, "fs.write_atomic() exceeds 16 MiB limit");
                }
                bytes.assign(args[1].asString().begin(), args[1].asString().end());
            } else {
                bytes = extractFsBytes(args[1], "fs.write_atomic", sp);
            }
            std::string p = checkFsPath(interp, args[0].asString(), true, sp);
            fs::path target(p);
            std::string tmpName = target.filename().string() + ".tmp." +
                                  std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
            fs::path tmpPath = target.parent_path() / tmpName;
            {
                std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
                if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "fs.write_atomic() failed to open temp file");
                if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                f.flush();
                if (!f.good()) {
                    std::error_code rmEc;
                    fs::remove(tmpPath, rmEc);
                    throw DragonError(ErrorCategory::Runtime, sp, "fs.write_atomic() write failed");
                }
            }
            std::error_code ec;
            fs::rename(tmpPath, target, ec);
            if (ec) {
                std::error_code rmEc;
                fs::remove(tmpPath, rmEc);
                throw DragonError(ErrorCategory::Runtime, sp, "fs.write_atomic() rename failed: " + ec.message());
            }
            return Value(true);
        });
        addBuiltin(mod, "exists", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.exists() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::error_code ec;
            return Value(fs::exists(p, ec));
        });
        addBuiltin(mod, "is_file", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.is_file() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::error_code ec;
            return Value(fs::is_regular_file(p, ec));
        });
        addBuiltin(mod, "is_dir", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.is_dir() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::error_code ec;
            return Value(fs::is_directory(p, ec));
        });
        addBuiltin(mod, "is_symlink", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.is_symlink() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::error_code ec;
            return Value(fs::is_symlink(fs::path(args[0].asString()), ec));
        });
        addBuiltin(mod, "stat", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.stat() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::error_code ec;
            if (!fs::exists(p, ec)) throw DragonError(ErrorCategory::Runtime, sp, "fs.stat() path does not exist: " + p);
            bool isFile = fs::is_regular_file(p, ec);
            bool isDir = fs::is_directory(p, ec);
            bool isSym = fs::is_symlink(fs::path(args[0].asString()), ec);
            int64_t sz = isFile ? static_cast<int64_t>(fs::file_size(p, ec)) : 0;
            auto ft = fs::last_write_time(p, ec);
            int64_t modMs = ec ? 0 : std::chrono::duration_cast<std::chrono::milliseconds>(ft.time_since_epoch()).count();
            auto m = std::make_shared<MapData>();
            m->entries[MapKey(std::string("size"))] = Value(sz);
            m->entries[MapKey(std::string("is_file"))] = Value(isFile);
            m->entries[MapKey(std::string("is_dir"))] = Value(isDir);
            m->entries[MapKey(std::string("is_symlink"))] = Value(isSym);
            m->entries[MapKey(std::string("modified_ms"))] = Value(modMs);
            return Value(m);
        });
        addBuiltin(mod, "copy", 2, 2, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.copy() expects (string, string)");
            std::string src = checkFsPath(interp, args[0].asString(), false, sp);
            std::string dst = checkFsPath(interp, args[1].asString(), true, sp);
            std::error_code ec;
            if (!fs::is_regular_file(src, ec)) throw DragonError(ErrorCategory::Runtime, sp, "fs.copy() source is not a file: " + src);
            auto sz = fs::file_size(src, ec);
            if (ec || sz > kMaxFsBytes) throw DragonError(ErrorCategory::Runtime, sp, "fs.copy() source exceeds 16 MiB limit");
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "fs.copy() failed: " + ec.message());
            return Value(true);
        });
        addBuiltin(mod, "rename", 2, 2, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.rename() expects (string, string)");
            std::string src = checkFsPath(interp, args[0].asString(), true, sp);
            std::string dst = checkFsPath(interp, args[1].asString(), true, sp);
            std::error_code ec;
            fs::rename(src, dst, ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "fs.rename() failed: " + ec.message());
            return Value(true);
        });
        addBuiltin(mod, "mkdir", 1, 2, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.mkdir() expects (string[, bool])");
            bool recursive = false;
            if (args.size() == 2) {
                if (!args[1].isBool()) throw DragonError(ErrorCategory::Runtime, sp, "fs.mkdir() recursive must be bool");
                recursive = args[1].asBool();
            }
            std::string p = checkFsPath(interp, args[0].asString(), true, sp);
            std::error_code ec;
            bool ok = recursive ? fs::create_directories(p, ec) : fs::create_directory(p, ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "fs.mkdir() failed: " + ec.message());
            return Value(ok);
        });
        addBuiltin(mod, "list_dir", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.list_dir() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), false, sp);
            std::error_code ec;
            if (!fs::is_directory(p, ec)) throw DragonError(ErrorCategory::Runtime, sp, "fs.list_dir() not a directory: " + p);
            std::vector<std::string> names;
            for (const auto& entry : fs::directory_iterator(p, ec)) {
                if (ec) break;
                names.push_back(entry.path().filename().string());
                if (names.size() >= kMaxDirEntries) {
                    throw DragonError(ErrorCategory::Runtime, sp, "fs.list_dir() exceeded 10000-entry limit");
                }
            }
            std::sort(names.begin(), names.end());
            auto list = std::make_shared<std::vector<Value>>();
            list->reserve(names.size());
            for (auto& n : names) list->push_back(Value(std::move(n)));
            return Value(list);
        });
        addBuiltin(mod, "remove", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.remove() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), true, sp);
            std::error_code ec;
            bool ok = fs::remove(p, ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "fs.remove() failed: " + ec.message());
            return Value(ok);
        });
        addBuiltin(mod, "remove_dir", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.remove_dir() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), true, sp);
            std::error_code ec;
            if (!fs::is_directory(p, ec)) throw DragonError(ErrorCategory::Runtime, sp, "fs.remove_dir() not a directory: " + p);
            bool ok = fs::remove(p, ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "fs.remove_dir() failed (directory must be empty): " + ec.message());
            return Value(ok);
        });
        addBuiltin(mod, "temp_file", 0, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            std::string prefix = "dragon_";
            if (args.size() == 1) {
                if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.temp_file() prefix must be string");
                prefix = args[0].asString();
            }
            fs::path base = interp.config().sandboxRoot.empty()
                                ? fs::temp_directory_path()
                                : fs::path(interp.config().sandboxRoot);
            std::string baseChecked = checkFsPath(interp, base.string(), true, sp);
            std::string name = prefix + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
            std::string full = checkFsPath(interp, (fs::path(baseChecked) / name).string(), true, sp);
            std::ofstream f(full, std::ios::binary | std::ios::trunc);
            if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "fs.temp_file() failed to create temp file");
            return Value(full);
        });
        addBuiltin(mod, "temp_dir", 0, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            std::string prefix = "dragon_dir_";
            if (args.size() == 1) {
                if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.temp_dir() prefix must be string");
                prefix = args[0].asString();
            }
            fs::path base = interp.config().sandboxRoot.empty()
                                ? fs::temp_directory_path()
                                : fs::path(interp.config().sandboxRoot);
            std::string baseChecked = checkFsPath(interp, base.string(), true, sp);
            std::string name = prefix + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
            std::string full = checkFsPath(interp, (fs::path(baseChecked) / name).string(), true, sp);
            std::error_code ec;
            if (!fs::create_directory(full, ec)) {
                throw DragonError(ErrorCategory::Runtime, sp, "fs.temp_dir() failed: " + ec.message());
            }
            return Value(full);
        });
        return mod;
    }

    if (name == "std/datetime") {
        addBuiltin(mod, "now_ms", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::system_clock::now().time_since_epoch())
                          .count();
            return Value(static_cast<int64_t>(ms));
        });
        addBuiltin(mod, "now_sec", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
            auto sec = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
            return Value(static_cast<int64_t>(sec));
        });
        return mod;
    }

    if (name == "std/random") {
        addBuiltin(mod, "seed", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "random.seed() expects an int");
            globalRng().seed(static_cast<uint64_t>(args[0].asInt()));
            return Value();
        });
        addBuiltin(mod, "rand_int", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "random.rand_int() expects (int, int)");
            }
            int64_t lo = args[0].asInt();
            int64_t hi = args[1].asInt();
            if (lo > hi) throw DragonError(ErrorCategory::Runtime, sp, "random.rand_int() min > max");
            std::uniform_int_distribution<int64_t> dist(lo, hi);
            return Value(dist(globalRng()));
        });
        addBuiltin(mod, "rand_float", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
            std::uniform_real_distribution<double> dist(0.0, 1.0);
            return Value(dist(globalRng()));
        });
        return mod;
    }

    if (name == "std/testing") {
        addBuiltin(mod, "assert_eq", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].equals(args[1])) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "Assertion failed: expected " + args[1].toString() + ", got " + args[0].toString());
            }
            return Value(true);
        });
        addBuiltin(mod, "assert_true", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isTruthy()) {
                throw DragonError(ErrorCategory::Runtime, sp, "Assertion failed: expected truthy value");
            }
            return Value(true);
        });
        return mod;
    }

    if (name == "std/io") {
        copyGlobal(interpreter, mod, "input");
        addBuiltin(mod, "println", 0, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan&) -> Value {
            if (!args.empty()) std::cout << args[0].toString();
            std::cout << "\n";
            return Value();
        });
        return mod;
    }

    throw DragonError(ErrorCategory::Runtime, span, "Unknown standard library module: '" + name + "'");
}

} // namespace dragon
