#include "value.h"

#include <cmath>
#include <cstdint>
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

struct PairHash {
    size_t operator()(const std::pair<const void*, const void*>& p) const noexcept {
        auto h1 = std::hash<const void*>{}(p.first);
        auto h2 = std::hash<const void*>{}(p.second);
        return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
    }
};

} // namespace

bool toMapKey(const Value& v, MapKey& outKey) {
    if (v.isNull()) {
        outKey = std::monostate{};
        return true;
    }
    if (v.isInt()) {
        outKey = v.asInt();
        return true;
    }
    if (v.isBool()) {
        outKey = v.asBool();
        return true;
    }
    if (v.isString()) {
        outKey = v.asString();
        return true;
    }
    return false;
}

Value mapKeyToValue(const MapKey& key) {
    if (std::holds_alternative<std::monostate>(key)) return Value();
    if (auto* iv = std::get_if<int64_t>(&key)) return Value(*iv);
    if (auto* bv = std::get_if<bool>(&key)) return Value(*bv);
    if (auto* sv = std::get_if<std::string>(&key)) return Value(*sv);
    return Value();
}

Value StructType::call(Interpreter&,
                       const std::vector<Value>& args,
                       const SourceSpan&) {
    auto inst = std::make_shared<StructInstance>();
    inst->type = shared_from_this();
    for (size_t i = 0; i < fields.size(); ++i) {
        inst->fields[fields[i]] = args[i];
    }
    return Value(inst);
}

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

bool wouldCreateContainerCycle(const void* targetPtr, const Value& candidate) {
    if (!targetPtr) return false;
    std::unordered_set<const void*> visited;
    std::vector<Value> stack;
    stack.push_back(candidate);

    while (!stack.empty()) {
        Value cur = std::move(stack.back());
        stack.pop_back();

        if (cur.isList()) {
            const void* ptr = cur.asList().get();
            if (ptr == targetPtr) return true;
            if (!visited.insert(ptr).second) continue;
            for (const auto& elem : *cur.asList()) {
                if (elem.isList() || elem.isMap() || elem.isStructInstance()) {
                    stack.push_back(elem);
                }
            }
        } else if (cur.isMap()) {
            const void* ptr = cur.asMap().get();
            if (ptr == targetPtr) return true;
            if (!visited.insert(ptr).second) continue;
            for (const auto& kv : cur.asMap()->entries) {
                if (kv.second.isList() || kv.second.isMap() || kv.second.isStructInstance()) {
                    stack.push_back(kv.second);
                }
            }
        } else if (cur.isStructInstance()) {
            const void* ptr = cur.asStructInstance().get();
            if (ptr == targetPtr) return true;
            if (!visited.insert(ptr).second) continue;
            for (const auto& kv : cur.asStructInstance()->fields) {
                if (kv.second.isList() || kv.second.isMap() || kv.second.isStructInstance()) {
                    stack.push_back(kv.second);
                }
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
    if (isMap()) return "map";
    if (isCallable()) return "function";
    if (isStructType()) return "struct";
    if (isStructInstance()) return asStructInstance()->type->structName;
    if (isModule()) return "module";
    return "unknown";
}

namespace {

std::string toStringWithVisited(const Value& val, std::unordered_set<const void*>& visiting) {
    if (val.isNull()) return "null";
    if (val.isInt()) return std::to_string(val.asInt());
    if (val.isFloat()) {
        std::ostringstream oss;
        oss << val.asFloat();
        return oss.str();
    }
    if (val.isBool()) return val.asBool() ? "true" : "false";
    if (val.isString()) return val.asString();
    if (val.isCallable()) return "<fn " + val.asCallable()->name() + ">";
    if (val.isStructType()) return "<struct " + val.asStructType()->structName + ">";
    if (val.isModule()) return "<module " + val.asModule()->name + ">";

    if (val.isMap()) {
        const void* ptr = val.asMap().get();
        if (!visiting.insert(ptr).second) return "{...}";
        std::ostringstream oss;
        oss << "{";
        bool first = true;
        for (const auto& kv : val.asMap()->entries) {
            if (!first) oss << ", ";
            first = false;
            Value k = mapKeyToValue(kv.first);
            if (k.isString()) {
                oss << "\"" << k.asString() << "\"";
            } else {
                oss << toStringWithVisited(k, visiting);
            }
            oss << ": ";
            if (kv.second.isString()) {
                oss << "\"" << kv.second.asString() << "\"";
            } else {
                oss << toStringWithVisited(kv.second, visiting);
            }
        }
        oss << "}";
        visiting.erase(ptr);
        return oss.str();
    }

    if (val.isStructInstance()) {
        const void* ptr = val.asStructInstance().get();
        if (!visiting.insert(ptr).second) return val.asStructInstance()->type->structName + "{...}";
        const auto& inst = *val.asStructInstance();
        std::ostringstream oss;
        oss << inst.type->structName << "{";
        for (size_t i = 0; i < inst.type->fields.size(); ++i) {
            if (i > 0) oss << ", ";
            const auto& f = inst.type->fields[i];
            auto it = inst.fields.find(f);
            oss << f << ": " << (it != inst.fields.end() ? toStringWithVisited(it->second, visiting) : "null");
        }
        oss << "}";
        visiting.erase(ptr);
        return oss.str();
    }

    // Iterative list formatting with cycle detection
    struct Frame {
        const std::vector<Value>* list;
        size_t index;
    };
    std::ostringstream oss;
    std::vector<Frame> stack;

    const auto* root = val.asList().get();
    if (!visiting.insert(root).second) return "[...]";
    oss << "[";
    stack.push_back(Frame{root, 0});

    while (!stack.empty()) {
        Frame& top = stack.back();
        if (top.index >= top.list->size()) {
            oss << "]";
            visiting.erase(top.list);
            stack.pop_back();
            continue;
        }

        if (top.index > 0) {
            oss << ", ";
        }
        const Value& elem = (*top.list)[top.index++];
        if (elem.isString()) {
            oss << "\"" << elem.asString() << "\"";
        } else if (elem.isList()) {
            const auto* child = elem.asList().get();
            if (!visiting.insert(child).second) {
                oss << "[...]";
            } else {
                oss << "[";
                stack.push_back(Frame{child, 0});
            }
        } else {
            oss << toStringWithVisited(elem, visiting);
        }
    }

    return oss.str();
}

} // namespace

std::string Value::toString() const {
    std::unordered_set<const void*> visiting;
    return toStringWithVisited(*this, visiting);
}

bool Value::isTruthy() const {
    if (isNull()) return false;
    if (isBool()) return asBool();
    if (isInt()) return asInt() != 0;
    if (isFloat()) return asFloat() != 0.0;
    if (isString()) return !asString().empty();
    if (isList()) return !asList()->empty();
    if (isMap()) return !asMap()->entries.empty();
    return true;
}

bool Value::equals(const Value& other) const {
    std::vector<std::pair<const Value*, const Value*>> stack;
    std::unordered_set<std::pair<const void*, const void*>, PairHash> visitedPairs;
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
            const void* pa = a->asList().get();
            const void* pb = b->asList().get();
            if (pa == pb) continue;
            if (!visitedPairs.emplace(pa, pb).second) continue;

            const auto& va = *a->asList();
            const auto& vb = *b->asList();
            if (va.size() != vb.size()) return false;
            for (size_t i = 0; i < va.size(); ++i) {
                stack.emplace_back(&va[i], &vb[i]);
            }
            continue;
        }
        if (a->isMap() && b->isMap()) {
            const void* pa = a->asMap().get();
            const void* pb = b->asMap().get();
            if (pa == pb) continue;
            if (!visitedPairs.emplace(pa, pb).second) continue;

            const auto& ma = a->asMap()->entries;
            const auto& mb = b->asMap()->entries;
            if (ma.size() != mb.size()) return false;
            for (const auto& kv : ma) {
                auto it = mb.find(kv.first);
                if (it == mb.end()) return false;
                stack.emplace_back(&kv.second, &it->second);
            }
            continue;
        }
        if (a->isCallable() && b->isCallable()) {
            if (a->asCallable().get() != b->asCallable().get()) return false;
            continue;
        }
        if (a->isStructType() && b->isStructType()) {
            if (a->asStructType().get() != b->asStructType().get()) return false;
            continue;
        }
        if (a->isStructInstance() && b->isStructInstance()) {
            if (a->asStructInstance().get() != b->asStructInstance().get()) return false;
            continue;
        }
        if (a->isModule() && b->isModule()) {
            if (a->asModule().get() != b->asModule().get()) return false;
            continue;
        }
        return false;
    }
    return true;
}

} // namespace dragon
