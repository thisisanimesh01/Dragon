#ifndef DRAGON_VALUE_H
#define DRAGON_VALUE_H

#include "diagnostic.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace dragon {

class Interpreter;
struct Value;

using ListPtr = std::shared_ptr<std::vector<Value>>;

class Callable {
public:
    virtual ~Callable() = default;
    virtual std::string name() const = 0;
    virtual size_t minArity() const = 0;
    virtual size_t maxArity() const = 0;
    virtual Value call(Interpreter& interpreter,
                       const std::vector<Value>& args,
                       const SourceSpan& callSpan) = 0;
};

using CallablePtr = std::shared_ptr<Callable>;

struct Value {
    using VariantType = std::variant<
        std::monostate,
        int64_t,
        double,
        bool,
        std::string,
        ListPtr,
        CallablePtr>;

    VariantType data;

    Value() : data(std::monostate{}) {}
    Value(std::monostate) : data(std::monostate{}) {}
    Value(int64_t v) : data(v) {}
    Value(double v) : data(v) {}
    Value(bool v) : data(v) {}
    Value(std::string v) : data(std::move(v)) {}
    Value(const char* v) : data(std::string(v)) {}
    Value(ListPtr v) : data(std::move(v)) {}
    Value(CallablePtr v) : data(std::move(v)) {}

    bool isNull() const { return std::holds_alternative<std::monostate>(data); }
    bool isInt() const { return std::holds_alternative<int64_t>(data); }
    bool isFloat() const { return std::holds_alternative<double>(data); }
    bool isNumber() const { return isInt() || isFloat(); }
    bool isBool() const { return std::holds_alternative<bool>(data); }
    bool isString() const { return std::holds_alternative<std::string>(data); }
    bool isList() const { return std::holds_alternative<ListPtr>(data); }
    bool isCallable() const { return std::holds_alternative<CallablePtr>(data); }

    int64_t asInt() const { return std::get<int64_t>(data); }
    double asFloat() const { return std::get<double>(data); }
    double toDouble() const { return isInt() ? static_cast<double>(asInt()) : asFloat(); }
    bool asBool() const { return std::get<bool>(data); }
    const std::string& asString() const { return std::get<std::string>(data); }
    const ListPtr& asList() const { return std::get<ListPtr>(data); }
    const CallablePtr& asCallable() const { return std::get<CallablePtr>(data); }

    std::string typeName() const;
    std::string toString() const;
    bool isTruthy() const;
    bool equals(const Value& other) const;
};

// Exact numeric comparison: returns -1, 0, or 1; sets unordered=true if either is NaN.
int compareNumbers(const Value& a, const Value& b, bool& unordered);

// Returns true if storing `candidate` inside `targetList` would create a cycle.
bool wouldCreateListCycle(const std::vector<Value>* targetList, const Value& candidate);

class BuiltinFunction : public Callable {
public:
    using NativeFn = std::function<Value(Interpreter&, const std::vector<Value>&, const SourceSpan&)>;

    BuiltinFunction(std::string name, size_t minArity, size_t maxArity, NativeFn fn)
        : name_(std::move(name)), minArity_(minArity), maxArity_(maxArity), fn_(std::move(fn)) {}

    std::string name() const override { return name_; }
    size_t minArity() const override { return minArity_; }
    size_t maxArity() const override { return maxArity_; }
    Value call(Interpreter& interpreter,
               const std::vector<Value>& args,
               const SourceSpan& callSpan) override {
        return fn_(interpreter, args, callSpan);
    }

private:
    std::string name_;
    size_t minArity_;
    size_t maxArity_;
    NativeFn fn_;
};

} // namespace dragon

#endif // DRAGON_VALUE_H
