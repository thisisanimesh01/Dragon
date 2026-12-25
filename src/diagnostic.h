#ifndef DRAGON_DIAGNOSTIC_H
#define DRAGON_DIAGNOSTIC_H

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace dragon {

struct SourceSpan {
    std::string filename = "<input>";
    size_t line = 1;
    size_t column = 1;
    size_t startOffset = 0;
    size_t endOffset = 0;
};

enum class ErrorCategory {
    Lexical,
    Syntax,
    Semantic,
    Runtime
};

std::string categoryName(ErrorCategory category);
int exitCodeFor(ErrorCategory category);

class DragonError : public std::runtime_error {
public:
    DragonError(ErrorCategory category,
                SourceSpan span,
                const std::string& message,
                std::vector<std::string> callStack = {})
        : std::runtime_error(message),
          category_(category),
          span_(std::move(span)),
          callStack_(std::move(callStack)) {}

    ErrorCategory category() const noexcept { return category_; }
    const SourceSpan& span() const noexcept { return span_; }
    const std::vector<std::string>& callStack() const noexcept { return callStack_; }

private:
    ErrorCategory category_;
    SourceSpan span_;
    std::vector<std::string> callStack_;
};

std::string formatDiagnostic(const DragonError& err, const std::string& sourceCode);

} // namespace dragon

#endif // DRAGON_DIAGNOSTIC_H
