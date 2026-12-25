#include "value.h"

#include <cmath>
#include <limits>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace dragon {

namespace {

int compareIntAndDouble(int64_t i, double d, bool& unordered) {
    if (std::isnan(d)) {
        unordered = true;
        return 0;
    }
    unordered = false;
    if (d < -9223372036854775808.0) return 1;
    if (d >= 9223372036854775808.0) return -1;

    double fl = std::floor(d);
    int64_t flInt = static_cast<int64_t>(fl);
    if (fl == d) {
        if (i < flInt) return -1;
        if (i > flInt) return 1;
        return 0;
    }
    return (i <= flInt) ? -1 : 1;
}

void toStringHelper(const Value& v,
                    std::ostringstream& oss,
                    std::unordered_set<const std::vector<Value>*>& visiting) {
    if (v.isNull()) {
        oss << "null";
    } else if (v.isInt()) {
        oss << v.asInt();
    } else if (v.isFloat()) {
        oss << v.asFloat();
    } else if (v.isBool()) {
        oss << (v.asBool() ? "true" : "false");
    } else if (v.isString()) {
        oss << v.asString();
    } else if (v.isList()) {
        const auto* ptr = v.asList().get();
        if (!visiting.insert(ptr).second) {
            oss << "[...]";
            return;
        }
        oss << "[";
        const auto& elems = *ptr;
        for (size_t i = 0; i < elems.size(); ++i) {
            if (i > 0) oss << ", ";
            if (elems[i].isString()) {
                oss << "\"" << elems[i].asString() << "\"";
            } else {
                toStringHelper(elems[i], oss, visiting);
            }
        }
        oss << "]";
        visiting.erase(ptr);
    } else if (v.isCallable()) {
        oss << "<fn " << v.asCallable()->name() << ">";
    } else {
        oss << "<unknown>";
    }
}

} // namespace

int compareNumbers(const Value& a, const Value& b, bool& unordered) {
    unordered = false;
    if (a.isInt() && b.isInt()) {
        int64_t x = a.asInt();
        int64_t y = b.asInt();
        return (x < y) ? -1 : (x > y ? 1 : 0);
    }
    if (a.isFloat() && b.isFloat()) {
        double x = a.asFloat();
        double y = b.asFloat();
        if (std::isnan(x) || std::isnan(y)) {
            unordered = true;
            return 0;
        }
        return (x < y) ? -1 : (x > y ? 1 : 0);
    }
    if (a.isInt() && b.isFloat()) {
        return compareIntAndDouble(a.asInt(), b.asFloat(), unordered);
    }
    if (a.isFloat() && b.isInt()) {
        int cmp = compareIntAndDouble(b.asInt(), a.asFloat(), unordered);
        return -cmp;
    }
    unordered = true;
    return 0;
}

bool wouldCreateListCycle(const std::vector<Value>* targetList, const Value& candidate) {
    if (!targetList || !candidate.isList()) {
        return false;
    }
    std::unordered_set<const std::vector<Value>*> visited;
    std::vector<const std::vector<Value>*> stack;
    stack.push_back(candidate.asList().get());

    while (!stack.empty()) {
        const auto* cur = stack.back();
        stack.pop_back();
        if (cur == targetList) {
            return true;
        }
        if (!visited.insert(cur).second) {
            continue;
        }
        for (const auto& elem : *cur) {
            if (elem.isList()) {
                stack.push_back(elem.asList().get());
            }
        }
    }
    return false;
}

std::string Value::typeName() const {
    if (isNull()) return "null";
    if (isInt()) return "int";
    if (isFloat()) return "float";
    if (isBool()) return "bool";
    if (isString()) return "string";
    if (isList()) return "list";
    if (isCallable()) return "function";
    return "unknown";
}

std::string Value::toString() const {
    std::ostringstream oss;
    std::unordered_set<const std::vector<Value>*> visiting;
    toStringHelper(*this, oss, visiting);
    return oss.str();
}

bool Value::isTruthy() const {
    if (isNull()) return false;
    if (isBool()) return asBool();
    if (isInt()) return asInt() != 0;
    if (isFloat()) return asFloat() != 0.0;
    if (isString()) return !asString().empty();
    if (isList()) return !asList()->empty();
    return true;
}

bool Value::equals(const Value& other) const {
    std::vector<std::pair<const Value*, const Value*>> stack;
    stack.emplace_back(this, &other);

    while (!stack.empty()) {
        const Value* a = stack.back().first;
        const Value* b = stack.back().second;
        stack.pop_back();

        if (a->isNull() && b->isNull()) continue;
        if (a->isNumber() && b->isNumber()) {
            bool unordered = false;
            int cmp = compareNumbers(*a, *b, unordered);
            if (unordered || cmp != 0) return false;
            continue;
        }
        if (a->isBool() && b->isBool()) {
            if (a->asBool() != b->asBool()) return false;
            continue;
        }
        if (a->isString() && b->isString()) {
            if (a->asString() != b->asString()) return false;
            continue;
        }
        if (a->isList() && b->isList()) {
            const auto& va = *a->asList();
            const auto& vb = *b->asList();
            if (va.size() != vb.size()) return false;
            for (size_t i = 0; i < va.size(); ++i) {
                stack.emplace_back(&va[i], &vb[i]);
            }
            continue;
        }
        if (a->isCallable() && b->isCallable()) {
            if (a->asCallable().get() != b->asCallable().get()) return false;
            continue;
        }
        return false;
    }
    return true;
}

} // namespace dragon
