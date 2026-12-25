#include "builtins.h"

#include "interpreter.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>

namespace dragon {

namespace {

void registerFn(const std::shared_ptr<Environment>& env,
                const std::string& name,
                size_t minArity,
                size_t maxArity,
                BuiltinFunction::NativeFn fn) {
    SourceSpan builtinSpan{"<builtin>", 1, 1, 0, 0};
    auto callable = std::make_shared<BuiltinFunction>(name, minArity, maxArity, std::move(fn));
    env->define(name, Value(callable), true, builtinSpan);
}

double requireNumber(const Value& v, const std::string& fnName, const SourceSpan& span) {
    if (!v.isNumber()) {
        throw DragonError(ErrorCategory::Runtime, span,
                          fnName + "() expects a numeric argument, got " + v.typeName());
    }
    return v.toDouble();
}

} // namespace

void registerStdlib(const std::shared_ptr<Environment>& globals) {
    registerFn(globals, "len", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (args[0].isList()) {
            return static_cast<int64_t>(args[0].asList()->size());
        }
        if (args[0].isString()) {
            return static_cast<int64_t>(args[0].asString().size());
        }
        throw DragonError(ErrorCategory::Runtime, span,
                          "len() expects a list or string, got " + args[0].typeName());
    });

    registerFn(globals, "type", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan&) -> Value {
        return Value(args[0].typeName());
    });

    registerFn(globals, "str", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan&) -> Value {
        return Value(args[0].toString());
    });

    registerFn(globals, "bool", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan&) -> Value {
        return Value(args[0].isTruthy());
    });

    registerFn(globals, "int", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        const Value& v = args[0];
        if (v.isInt()) return v;
        if (v.isFloat()) {
            double d = v.asFloat();
            if (std::isnan(d) || std::isinf(d) ||
                d < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
                d >= 9223372036854775808.0) {
                throw DragonError(ErrorCategory::Runtime, span, "Float value out of int64 range");
            }
            return static_cast<int64_t>(d);
        }
        if (v.isBool()) return static_cast<int64_t>(v.asBool() ? 1 : 0);
        if (v.isString()) {
            const std::string& s = v.asString();
            if (s.empty()) {
                throw DragonError(ErrorCategory::Runtime, span, "Cannot convert empty string to int");
            }
            try {
                size_t idx = 0;
                int64_t parsed = std::stoll(s, &idx, 10);
                while (idx < s.size() && std::isspace(static_cast<unsigned char>(s[idx]))) {
                    idx++;
                }
                if (idx != s.size()) {
                    throw DragonError(ErrorCategory::Runtime, span, "Invalid integer string: \"" + s + "\"");
                }
                return parsed;
            } catch (const DragonError&) {
                throw;
            } catch (const std::exception&) {
                throw DragonError(ErrorCategory::Runtime, span, "Cannot convert string \"" + s + "\" to int");
            }
        }
        throw DragonError(ErrorCategory::Runtime, span, "Cannot convert " + v.typeName() + " to int");
    });

    registerFn(globals, "float", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        const Value& v = args[0];
        if (v.isFloat()) return v;
        if (v.isInt()) return static_cast<double>(v.asInt());
        if (v.isBool()) return v.asBool() ? 1.0 : 0.0;
        if (v.isString()) {
            const std::string& s = v.asString();
            if (s.empty()) {
                throw DragonError(ErrorCategory::Runtime, span, "Cannot convert empty string to float");
            }
            try {
                size_t idx = 0;
                double parsed = std::stod(s, &idx);
                while (idx < s.size() && std::isspace(static_cast<unsigned char>(s[idx]))) {
                    idx++;
                }
                if (idx != s.size()) {
                    throw DragonError(ErrorCategory::Runtime, span, "Invalid float string: \"" + s + "\"");
                }
                return parsed;
            } catch (const DragonError&) {
                throw;
            } catch (const std::exception&) {
                throw DragonError(ErrorCategory::Runtime, span, "Cannot convert string \"" + s + "\" to float");
            }
        }
        throw DragonError(ErrorCategory::Runtime, span, "Cannot convert " + v.typeName() + " to float");
    });

    registerFn(globals, "abs", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        const Value& v = args[0];
        if (v.isInt()) {
            int64_t x = v.asInt();
            if (x == std::numeric_limits<int64_t>::min()) {
                throw DragonError(ErrorCategory::Runtime, span, "Integer overflow in abs()");
            }
            return x < 0 ? -x : x;
        }
        if (v.isFloat()) {
            return std::fabs(v.asFloat());
        }
        throw DragonError(ErrorCategory::Runtime, span, "abs() expects a number, got " + v.typeName());
    });

    registerFn(globals, "min", 1, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (args.size() == 1) {
            if (!args[0].isList()) {
                throw DragonError(ErrorCategory::Runtime, span, "min() with 1 argument expects a list");
            }
            const auto& elems = *args[0].asList();
            if (elems.empty()) {
                throw DragonError(ErrorCategory::Runtime, span, "min() argument is an empty list");
            }
            Value best = elems[0];
            if (!best.isNumber()) {
                throw DragonError(ErrorCategory::Runtime, span, "min() list elements must be numbers");
            }
            for (size_t i = 1; i < elems.size(); ++i) {
                if (!elems[i].isNumber()) {
                    throw DragonError(ErrorCategory::Runtime, span, "min() list elements must be numbers");
                }
                if (elems[i].toDouble() < best.toDouble()) {
                    best = elems[i];
                }
            }
            return best;
        }
        double a = requireNumber(args[0], "min", span);
        double b = requireNumber(args[1], "min", span);
        return (a <= b) ? args[0] : args[1];
    });

    registerFn(globals, "max", 1, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (args.size() == 1) {
            if (!args[0].isList()) {
                throw DragonError(ErrorCategory::Runtime, span, "max() with 1 argument expects a list");
            }
            const auto& elems = *args[0].asList();
            if (elems.empty()) {
                throw DragonError(ErrorCategory::Runtime, span, "max() argument is an empty list");
            }
            Value best = elems[0];
            if (!best.isNumber()) {
                throw DragonError(ErrorCategory::Runtime, span, "max() list elements must be numbers");
            }
            for (size_t i = 1; i < elems.size(); ++i) {
                if (!elems[i].isNumber()) {
                    throw DragonError(ErrorCategory::Runtime, span, "max() list elements must be numbers");
                }
                if (elems[i].toDouble() > best.toDouble()) {
                    best = elems[i];
                }
            }
            return best;
        }
        double a = requireNumber(args[0], "max", span);
        double b = requireNumber(args[1], "max", span);
        return (a >= b) ? args[0] : args[1];
    });

    registerFn(globals, "sqrt", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        double x = requireNumber(args[0], "sqrt", span);
        if (x < 0.0) {
            throw DragonError(ErrorCategory::Runtime, span, "sqrt() domain error: negative argument");
        }
        return std::sqrt(x);
    });

    registerFn(globals, "pow", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        double base = requireNumber(args[0], "pow", span);
        double exp = requireNumber(args[1], "pow", span);
        return std::pow(base, exp);
    });

    registerFn(globals, "floor", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        double x = requireNumber(args[0], "floor", span);
        return static_cast<int64_t>(std::floor(x));
    });

    registerFn(globals, "ceil", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        double x = requireNumber(args[0], "ceil", span);
        return static_cast<int64_t>(std::ceil(x));
    });

    registerFn(globals, "push", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[0].isList()) {
            throw DragonError(ErrorCategory::Runtime, span, "push() expects a list as first argument");
        }
        args[0].asList()->push_back(args[1]);
        return static_cast<int64_t>(args[0].asList()->size());
    });

    registerFn(globals, "pop", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[0].isList()) {
            throw DragonError(ErrorCategory::Runtime, span, "pop() expects a list");
        }
        auto list = args[0].asList();
        if (list->empty()) {
            throw DragonError(ErrorCategory::Runtime, span, "pop() on empty list");
        }
        Value back = list->back();
        list->pop_back();
        return back;
    });

    registerFn(globals, "slice", 3, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[1].isInt() || !args[2].isInt()) {
            throw DragonError(ErrorCategory::Runtime, span, "slice() start and end must be integers");
        }
        int64_t start = args[1].asInt();
        int64_t end = args[2].asInt();
        if (args[0].isList()) {
            const auto& src = *args[0].asList();
            int64_t n = static_cast<int64_t>(src.size());
            start = std::max<int64_t>(0, std::min(start, n));
            end = std::max<int64_t>(start, std::min(end, n));
            auto result = std::make_shared<std::vector<Value>>(src.begin() + start, src.begin() + end);
            return Value(result);
        }
        if (args[0].isString()) {
            const std::string& src = args[0].asString();
            int64_t n = static_cast<int64_t>(src.size());
            start = std::max<int64_t>(0, std::min(start, n));
            end = std::max<int64_t>(start, std::min(end, n));
            return Value(src.substr(static_cast<size_t>(start), static_cast<size_t>(end - start)));
        }
        throw DragonError(ErrorCategory::Runtime, span, "slice() expects a list or string");
    });

    registerFn(globals, "range", 1, 3, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        for (const auto& a : args) {
            if (!a.isInt()) {
                throw DragonError(ErrorCategory::Runtime, span, "range() arguments must be integers");
            }
        }
        int64_t start = 0;
        int64_t stop = 0;
        int64_t step = 1;
        if (args.size() == 1) {
            stop = args[0].asInt();
        } else if (args.size() == 2) {
            start = args[0].asInt();
            stop = args[1].asInt();
        } else {
            start = args[0].asInt();
            stop = args[1].asInt();
            step = args[2].asInt();
        }
        if (step == 0) {
            throw DragonError(ErrorCategory::Runtime, span, "range() step cannot be zero");
        }
        auto result = std::make_shared<std::vector<Value>>();
        constexpr size_t kMaxRangeSize = 1000000;
        if (step > 0) {
            for (int64_t i = start; i < stop; i += step) {
                if (result->size() >= kMaxRangeSize) {
                    throw DragonError(ErrorCategory::Runtime, span, "range() exceeded maximum size (1000000)");
                }
                result->push_back(Value(i));
            }
        } else {
            for (int64_t i = start; i > stop; i += step) {
                if (result->size() >= kMaxRangeSize) {
                    throw DragonError(ErrorCategory::Runtime, span, "range() exceeded maximum size (1000000)");
                }
                result->push_back(Value(i));
            }
        }
        return Value(result);
    });

    registerFn(globals, "input", 0, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan&) -> Value {
        if (!args.empty()) {
            std::cout << args[0].toString() << std::flush;
        }
        std::string line;
        if (!std::getline(std::cin, line)) {
            return Value(std::monostate{});
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return Value(line);
    });

    registerFn(globals, "upper", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[0].isString()) {
            throw DragonError(ErrorCategory::Runtime, span, "upper() expects a string");
        }
        std::string s = args[0].asString();
        for (char& c : s) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return Value(s);
    });

    registerFn(globals, "lower", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[0].isString()) {
            throw DragonError(ErrorCategory::Runtime, span, "lower() expects a string");
        }
        std::string s = args[0].asString();
        for (char& c : s) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return Value(s);
    });

    registerFn(globals, "trim", 1, 1, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[0].isString()) {
            throw DragonError(ErrorCategory::Runtime, span, "trim() expects a string");
        }
        const std::string& s = args[0].asString();
        size_t first = 0;
        while (first < s.size() && std::isspace(static_cast<unsigned char>(s[first]))) {
            first++;
        }
        size_t last = s.size();
        while (last > first && std::isspace(static_cast<unsigned char>(s[last - 1]))) {
            last--;
        }
        return Value(s.substr(first, last - first));
    });

    registerFn(globals, "split", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[0].isString() || !args[1].isString()) {
            throw DragonError(ErrorCategory::Runtime, span, "split() expects two strings");
        }
        const std::string& s = args[0].asString();
        const std::string& sep = args[1].asString();
        if (sep.empty()) {
            throw DragonError(ErrorCategory::Runtime, span, "split() separator cannot be empty");
        }
        auto result = std::make_shared<std::vector<Value>>();
        size_t start = 0;
        size_t pos = 0;
        while ((pos = s.find(sep, start)) != std::string::npos) {
            result->push_back(Value(s.substr(start, pos - start)));
            start = pos + sep.size();
        }
        result->push_back(Value(s.substr(start)));
        return Value(result);
    });

    registerFn(globals, "join", 2, 2, [](Interpreter&, const std::vector<Value>& args, const SourceSpan& span) -> Value {
        if (!args[0].isList() || !args[1].isString()) {
            throw DragonError(ErrorCategory::Runtime, span, "join() expects (list, string)");
        }
        const auto& elems = *args[0].asList();
        const std::string& sep = args[1].asString();
        std::ostringstream oss;
        for (size_t i = 0; i < elems.size(); ++i) {
            if (i > 0) oss << sep;
            oss << elems[i].toString();
        }
        return Value(oss.str());
    });
}

} // namespace dragon
