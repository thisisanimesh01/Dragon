#include "environment.h"

namespace dragon {

void Environment::define(const std::string& name,
                         Value value,
                         bool allowRedefine,
                         const SourceSpan& span,
                         bool isConst) {
    if (!allowRedefine && values_.find(name) != values_.end()) {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Variable '" + name + "' is already declared in this scope");
    }
    if (allowRedefine && constNames_.find(name) != constNames_.end()) {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Cannot redeclare constant '" + name + "'");
    }
    values_[name] = std::move(value);
    if (isConst) {
        constNames_.insert(name);
    }
}

Value Environment::get(const std::string& name, const SourceSpan& span) const {
    auto it = values_.find(name);
    if (it != values_.end()) {
        return it->second;
    }
    if (parent_) {
        return parent_->get(name, span);
    }
    throw DragonError(ErrorCategory::Runtime, span,
                      "Undefined variable '" + name + "'");
}

void Environment::assign(const std::string& name, Value value, const SourceSpan& span) {
    auto it = values_.find(name);
    if (it != values_.end()) {
        if (constNames_.find(name) != constNames_.end()) {
            throw DragonError(ErrorCategory::Runtime, span,
                              "Cannot reassign constant '" + name + "'");
        }
        it->second = std::move(value);
        return;
    }
    if (parent_) {
        parent_->assign(name, std::move(value), span);
        return;
    }
    throw DragonError(ErrorCategory::Runtime, span,
                      "Cannot assign to undefined variable '" + name + "'");
}

bool Environment::hasLocal(const std::string& name) const {
    return values_.find(name) != values_.end();
}

void Environment::clear() {
    values_.clear();
    constNames_.clear();
}

} // namespace dragon
