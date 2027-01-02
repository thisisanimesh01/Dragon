#ifndef DRAGON_LSP_H
#define DRAGON_LSP_H

#include "lsp_analysis.h"
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace dragon {

class DragonLspServer {
public:
    static constexpr size_t kMaxMessageBytes = 4 * 1024 * 1024; // 4 MiB

    DragonLspServer();

    int run();
    int run(std::istream& in, std::ostream& out);
    void handleMessage(const std::string& jsonBody);
    std::string handleMessage(const std::string& jsonBody, std::ostream& out);

    // Testing / in-process harness support
    void setOutputSink(std::function<void(const std::string&)> sink) { outputSink_ = std::move(sink); }
    bool shutdownRequested() const noexcept { return shutdownRequested_; }
    bool exitRequested() const noexcept { return exitRequested_; }
    int exitCode() const noexcept { return exitCode_; }
    lsp::PositionEncoding positionEncoding() const noexcept { return encoding_; }
    const lsp::WorkspaceIndex& workspaceIndex() const noexcept { return workspace_; }

private:
    lsp::WorkspaceIndex workspace_;
    lsp::PositionEncoding encoding_ = lsp::PositionEncoding::Utf16;
    bool initialized_ = false;
    bool shutdownRequested_ = false;
    bool exitRequested_ = false;
    int exitCode_ = 0;
    bool snippetSupport_ = false;
    std::unordered_map<std::string, std::string> openTexts_;
    std::unordered_map<std::string, int64_t> docVersions_;
    std::unordered_set<std::string> cancelledIds_;
    std::function<void(const std::string&)> outputSink_;

    void emitMessage(const std::string& jsonBody);
    void sendResult(const std::string& idJson, const std::string& resultJson);
    void sendError(const std::string& idJson, int code, const std::string& message);
    void sendNotification(const std::string& method, const std::string& paramsJson);
    void publishDiagnostics(const std::string& uri, const lsp::DocumentAnalysis& doc);
    void clearDiagnostics(const std::string& uri);
};

} // namespace dragon

#endif // DRAGON_LSP_H
