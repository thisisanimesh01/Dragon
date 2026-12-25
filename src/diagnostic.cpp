#include "diagnostic.h"

#include <algorithm>
#include <sstream>

namespace dragon {

std::string categoryName(ErrorCategory category) {
    switch (category) {
        case ErrorCategory::Lexical: return "lexical";
        case ErrorCategory::Syntax: return "syntax";
        case ErrorCategory::Semantic: return "semantic";
        case ErrorCategory::Runtime: return "runtime";
    }
    return "error";
}

int exitCodeFor(ErrorCategory category) {
    switch (category) {
        case ErrorCategory::Lexical: return 2;
        case ErrorCategory::Syntax: return 3;
        case ErrorCategory::Semantic: return 4;
        case ErrorCategory::Runtime: return 5;
    }
    return 1;
}

static std::string extractLine(const std::string& sourceCode, size_t targetLine) {
    if (sourceCode.empty() || targetLine == 0) {
        return "";
    }
    size_t currentLine = 1;
    size_t lineStart = 0;
    for (size_t i = 0; i < sourceCode.size(); ++i) {
        if (currentLine == targetLine) {
            size_t lineEnd = sourceCode.find('\n', i);
            if (lineEnd == std::string::npos) {
                lineEnd = sourceCode.size();
            }
            std::string line = sourceCode.substr(i, lineEnd - i);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return line;
        }
        if (sourceCode[i] == '\n') {
            currentLine++;
            lineStart = i + 1;
        }
    }
    (void)lineStart;
    return "";
}

std::string formatDiagnostic(const DragonError& err, const std::string& sourceCode) {
    std::ostringstream out;
    const SourceSpan& span = err.span();

    out << span.filename << ":" << span.line << ":" << span.column << ": "
        << categoryName(err.category()) << " error: " << err.what();

    std::string lineText = extractLine(sourceCode, span.line);
    if (!lineText.empty()) {
        out << "\n  " << span.line << " | " << lineText << "\n";
        std::string lineNumStr = std::to_string(span.line);
        out << "  " << std::string(lineNumStr.size(), ' ') << " | ";

        size_t col = span.column > 0 ? span.column - 1 : 0;
        for (size_t i = 0; i < col && i < lineText.size(); ++i) {
            out << (lineText[i] == '\t' ? '\t' : ' ');
        }

        size_t highlightLen = 1;
        if (span.endOffset > span.startOffset) {
            highlightLen = std::min<size_t>(span.endOffset - span.startOffset,
                                           lineText.size() > col ? lineText.size() - col : 1);
            if (highlightLen == 0) {
                highlightLen = 1;
            }
        }
        out << "^";
        if (highlightLen > 1) {
            out << std::string(highlightLen - 1, '~');
        }
    }

    if (!err.callStack().empty()) {
        out << "\nCall stack (most recent call last):";
        for (const auto& frame : err.callStack()) {
            out << "\n  in " << frame;
        }
    }

    return out.str();
}

} // namespace dragon
