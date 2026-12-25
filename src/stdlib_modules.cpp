#include "stdlib_modules.h"

#include "interpreter.h"
#include "module_loader.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>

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

void jsonStringifyImpl(const Value& v, std::ostringstream& oss, int depth, const SourceSpan& span) {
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
        oss << '[';
        const auto& vec = *v.asList();
        for (size_t i = 0; i < vec.size(); ++i) {
            if (i > 0) oss << ',';
            jsonStringifyImpl(vec[i], oss, depth + 1, span);
        }
        oss << ']';
    } else if (v.isMap()) {
        oss << '{';
        bool first = true;
        for (const auto& kv : v.asMap()->entries) {
            if (!first) oss << ',';
            first = false;
            Value k = mapKeyToValue(kv.first);
            std::string keyStr = k.isString() ? k.asString() : k.toString();
            jsonStringifyImpl(Value(keyStr), oss, depth + 1, span);
            oss << ':';
            jsonStringifyImpl(kv.second, oss, depth + 1, span);
        }
        oss << '}';
    } else {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Cannot serialize value of type '" + v.typeName() + "' to JSON");
    }
}

std::mt19937_64& globalRng() {
    static std::mt19937_64 rng(0x5A17D2A901ULL);
    return rng;
}

} // namespace

ModulePtr createStdlibModule(Interpreter& interpreter,
                             const std::string& name,
                             const SourceSpan& span) {
    auto mod = std::make_shared<ModuleData>();
    mod->name = ModuleLoader::defaultAliasFor(name);
    mod->canonicalPath = name;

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
            return static_cast<int64_t>(std::llround(x));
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
            std::sort(res->begin(), res->end(), [&](const Value& a, const Value& b) {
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
            jsonStringifyImpl(args[0], oss, 0, sp);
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
        return mod;
    }

    if (name == "std/fs") {
        auto checkFsPath = [](Interpreter& interp, const std::string& p, const SourceSpan& sp) -> std::string {
            std::error_code ec;
            fs::path canon = fs::weakly_canonical(fs::path(p), ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "Invalid filesystem path: " + p);
            if (!interp.moduleLoader().isPathAllowed(canon.string())) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "Filesystem access denied outside sandbox root: " + canon.string());
            }
            return canon.string();
        };
        addBuiltin(mod, "read_text", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.read_text() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), sp);
            std::ifstream f(p, std::ios::binary);
            if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "Could not open file: " + p);
            std::ostringstream ss;
            ss << f.rdbuf();
            return Value(ss.str());
        });
        addBuiltin(mod, "write_text", 2, 2, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "fs.write_text() expects (string, string)");
            }
            std::string p = checkFsPath(interp, args[0].asString(), sp);
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            if (!f.is_open()) throw DragonError(ErrorCategory::Runtime, sp, "Could not write file: " + p);
            f << args[1].asString();
            return Value(true);
        });
        addBuiltin(mod, "exists", 1, 1, [checkFsPath](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "fs.exists() expects a string");
            std::string p = checkFsPath(interp, args[0].asString(), sp);
            std::error_code ec;
            return Value(fs::exists(p, ec));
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
