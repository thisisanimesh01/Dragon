#include "value.h"

#include <cmath>
#include <sstream>

namespace dragon {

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
    if (isNull()) return "null";
    if (isInt()) return std::to_string(asInt());
    if (isFloat()) {
        std::ostringstream oss;
        oss << asFloat();
        return oss.str();
    }
    if (isBool()) return asBool() ? "true" : "false";
    if (isString()) return asString();
    if (isList()) {
        std::ostringstream oss;
        oss << "[";
        const auto& elems = *asList();
        for (size_t i = 0; i < elems.size(); ++i) {
            if (i > 0) oss << ", ";
            if (elems[i].isString()) {
                oss << "\"" << elems[i].asString() << "\"";
            } else {
                oss << elems[i].toString();
            }
        }
        oss << "]";
        return oss.str();
    }
    if (isCallable()) {
        return "<fn " + asCallable()->name() + ">";
    }
    return "<unknown>";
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
    if (isNull() && other.isNull()) return true;
    if (isNumber() && other.isNumber()) {
        if (isInt() && other.isInt()) return asInt() == other.asInt();
        return toDouble() == other.toDouble();
    }
    if (isBool() && other.isBool()) return asBool() == other.asBool();
    if (isString() && other.isString()) return asString() == other.asString();
    if (isList() && other.isList()) {
        const auto& a = *asList();
        const auto& b = *other.asList();
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (!a[i].equals(b[i])) return false;
        }
        return true;
    }
    if (isCallable() && other.isCallable()) {
        return asCallable().get() == other.asCallable().get();
    }
    return false;
}

} // namespace dragon
