#include "lsp.h"

#include "ast.h"
#include "diagnostic.h"
#include "lexer.h"
#include "parser.h"
#include "semantic.h"
#include <cctype>
#include <sstream>
#include <vector>

namespace dragon {

namespace {

std::string jsonEscape(const std::string& s) {
    std::ostringstream oss;
    for (char c : s) {
        switch (c) {
            case '"': oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
            default: oss << c; break;
        }
    }
    return oss.str();
}

std::string extractJsonString(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return "";
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return "";
    pos++;
    std::string out;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') return out;
        if (c == '\\' && pos < json.size()) {
            char esc = json[pos++];
            switch (esc) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return "";
}

std::string extractJsonId(const std::string& json) {
    size_t pos = json.find("\"id\"");
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + 4);
    if (pos == std::string::npos) return "";
    pos++;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) pos++;
    if (pos >= json.size()) return "";
    if (json[pos] == '"') {
        size_t end = json.find('"', pos + 1);
        return end != std::string::npos ? json.substr(pos, end - pos + 1) : "";
    }
    size_t end = pos;
    while (end < json.size() && std::isdigit(static_cast<unsigned char>(json[end]))) end++;
    return json.substr(pos, end - pos);
}

void writeLspMessage(std::ostream& out, const std::string& body) {
    out << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
}

} // namespace

void DragonLspServer::publishDiagnostics(const std::string& uri, const std::string& text, std::ostream& out) {
    std::vector<DragonError> diags;
    try {
        auto tokens = tokenize(text, uri);
        auto prog = parse(tokens);
        SemanticAnalyzer sem;
        sem.analyze(prog);
    } catch (const ParseErrorCollection& errs) {
        for (const auto& e : errs.errors()) diags.push_back(e);
    } catch (const SemanticErrorCollection& errs) {
        for (const auto& e : errs.errors()) diags.push_back(e);
    } catch (const DragonError& e) {
        diags.push_back(e);
    } catch (...) {
    }

    std::ostringstream oss;
    oss << "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\""
        << jsonEscape(uri) << "\",\"diagnostics\":[";
    for (size_t i = 0; i < diags.size(); ++i) {
        if (i > 0) oss << ",";
        size_t line0 = diags[i].span().line > 0 ? diags[i].span().line - 1 : 0;
        size_t col0 = diags[i].span().column > 0 ? diags[i].span().column - 1 : 0;
        oss << "{\"range\":{\"start\":{\"line\":" << line0 << ",\"character\":" << col0
            << "},\"end\":{\"line\":" << line0 << ",\"character\":" << (col0 + 1)
            << "}},\"severity\":1,\"source\":\"dragon\",\"message\":\""
            << jsonEscape(diags[i].what()) << "\"}";
    }
    oss << "]}}";
    writeLspMessage(out, oss.str());
}

std::string DragonLspServer::handleMessage(const std::string& jsonBody, std::ostream& out) {
    std::string method = extractJsonString(jsonBody, "method");
    std::string id = extractJsonId(jsonBody);

    if (method == "initialize") {
        std::string resp =
            "{\"jsonrpc\":\"2.0\",\"id\":" + (id.empty() ? "1" : id) +
            ",\"result\":{\"capabilities\":{\"textDocumentSync\":1,"
            "\"completionProvider\":{\"resolveProvider\":false},"
            "\"hoverProvider\":true,"
            "\"documentSymbolProvider\":true,"
            "\"definitionProvider\":true}}}";
        writeLspMessage(out, resp);
        return resp;
    }

    if (method == "shutdown") {
        shutdownRequested_ = true;
        std::string resp = "{\"jsonrpc\":\"2.0\",\"id\":" + (id.empty() ? "null" : id) + ",\"result\":null}";
        writeLspMessage(out, resp);
        return resp;
    }

    if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
        std::string uri = extractJsonString(jsonBody, "uri");
        std::string text = extractJsonString(jsonBody, "text");
        if (!uri.empty()) {
            documents_[uri] = text;
            publishDiagnostics(uri, text, out);
        }
        return "";
    }

    if (method == "textDocument/didClose") {
        std::string uri = extractJsonString(jsonBody, "uri");
        documents_.erase(uri);
        return "";
    }

    if (method == "textDocument/completion") {
        std::ostringstream oss;
        oss << "{\"jsonrpc\":\"2.0\",\"id\":" << (id.empty() ? "1" : id) << ",\"result\":[";
        const char* items[] = {"let", "const", "say", "if", "else", "while", "for", "in",
                               "def", "fn", "return", "break", "continue", "try", "catch",
                               "finally", "throw", "struct", "import", "export", "len", "type",
                               "str", "int", "float", "push", "pop", "range"};
        for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
            if (i > 0) oss << ",";
            oss << "{\"label\":\"" << items[i] << "\",\"kind\":14}";
        }
        oss << "]}";
        writeLspMessage(out, oss.str());
        return oss.str();
    }

    if (method == "textDocument/hover") {
        std::string resp = "{\"jsonrpc\":\"2.0\",\"id\":" + (id.empty() ? "1" : id) +
                           ",\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":\"Dragon Language Symbol\"}}}";
        writeLspMessage(out, resp);
        return resp;
    }

    if (method == "textDocument/documentSymbol") {
        std::string uri = extractJsonString(jsonBody, "uri");
        std::ostringstream oss;
        oss << "{\"jsonrpc\":\"2.0\",\"id\":" << (id.empty() ? "1" : id) << ",\"result\":[";
        auto it = documents_.find(uri);
        if (it != documents_.end()) {
            try {
                auto prog = parse(tokenize(it->second, uri));
                bool first = true;
                for (const auto& s : prog.statements) {
                    std::string name;
                    int kind = 13;
                    if (auto* d = dynamic_cast<const DefStmt*>(s.get())) { name = d->name; kind = 12; }
                    else if (auto* st = dynamic_cast<const StructStmt*>(s.get())) { name = st->name; kind = 23; }
                    else if (auto* l = dynamic_cast<const LetStmt*>(s.get())) { name = l->name; kind = 13; }
                    if (!name.empty()) {
                        if (!first) oss << ",";
                        first = false;
                        size_t line0 = s->span.line > 0 ? s->span.line - 1 : 0;
                        oss << "{\"name\":\"" << jsonEscape(name) << "\",\"kind\":" << kind
                            << ",\"range\":{\"start\":{\"line\":" << line0 << ",\"character\":0},\"end\":{\"line\":" << line0 << ",\"character\":1}}"
                            << ",\"selectionRange\":{\"start\":{\"line\":" << line0 << ",\"character\":0},\"end\":{\"line\":" << line0 << ",\"character\":1}}}";
                    }
                }
            } catch (...) {
            }
        }
        oss << "]}";
        writeLspMessage(out, oss.str());
        return oss.str();
    }

    if (method == "textDocument/definition") {
        std::string resp = "{\"jsonrpc\":\"2.0\",\"id\":" + (id.empty() ? "1" : id) + ",\"result\":[]}";
        writeLspMessage(out, resp);
        return resp;
    }

    if (!id.empty()) {
        std::string resp = "{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"result\":null}";
        writeLspMessage(out, resp);
        return resp;
    }
    return "";
}

int DragonLspServer::run(std::istream& in, std::ostream& out) {
    std::string headerLine;
    while (std::getline(in, headerLine)) {
        if (!headerLine.empty() && headerLine.back() == '\r') headerLine.pop_back();
        if (headerLine.empty()) continue;

        size_t contentLength = 0;
        constexpr size_t kMaxLspMessageBytes = 16ULL * 1024ULL * 1024ULL;
        if (headerLine.rfind("Content-Length:", 0) == 0) {
            try {
                unsigned long parsed = std::stoul(headerLine.substr(15));
                if (parsed <= kMaxLspMessageBytes) {
                    contentLength = static_cast<size_t>(parsed);
                }
            } catch (...) {
                contentLength = 0;
            }
        }
        // Read remaining headers until blank line
        while (std::getline(in, headerLine)) {
            if (!headerLine.empty() && headerLine.back() == '\r') headerLine.pop_back();
            if (headerLine.empty()) break;
        }
        if (contentLength == 0) continue;

        std::string body(contentLength, '\0');
        if (!in.read(&body[0], static_cast<std::streamsize>(contentLength))) break;

        if (extractJsonString(body, "method") == "exit") {
            return shutdownRequested_ ? 0 : 1;
        }
        handleMessage(body, out);
    }
    return 0;
}

} // namespace dragon
