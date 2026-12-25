#ifndef DRAGON_ENVIRONMENT_H
#define DRAGON_ENVIRONMENT_H

#include "diagnostic.h"
#include "value.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace dragon {

class Environment : public std::enable_shared_from_this<Environment> {
public:
    explicit Environment(std::shared_ptr<Environment> parent = nullptr)
        : parent_(std::move(parent)) {}

    void define(const std::string& name, Value value, bool allowRedefine, const SourceSpan& span, bool isConst = false);
    Value get(const std::string& name, const SourceSpan& span) const;
    void assign(const std::string& name, Value value, const SourceSpan& span);
    bool hasLocal(const std::string& name) const;
    void clear();

    std::shared_ptr<Environment> parent() const { return parent_; }
    const std::unordered_map<std::string, Value>& values() const { return values_; }

private:
    std::shared_ptr<Environment> parent_;
    std::unordered_map<std::string, Value> values_;
    std::unordered_set<std::string> constNames_;
};

} // namespace dragon

#endif // DRAGON_ENVIRONMENT_H
