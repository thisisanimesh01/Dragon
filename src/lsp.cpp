#include "lsp.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <variant>

namespace dragon {

namespace {

// -------------------- Bounded RFC 8259 JSON Parser/Serializer --------------------

struct JVal;
using JArr = std::vector<JVal>;
using JObj = std::vector<std::pair<std::string, JVal>>;

struct JVal {
    enum Type { Null, Bool, Int, Double, String, Array, Object };
    Type type = Null;
    bool b = false;
    int64_t i = 0;
    double d = 0.0;
    std::string s;
    JArr arr;
    JObj obj;

    const JVal* get(const std::string& key) const {
        if (type != Object) return nullptr;
        for (const auto& kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    std::string asString(const std::string& def = "") const {
        return type == String ? s : def;
    }

    int64_t asInt(int64_t def = 0) const {
        if (type == Int) return i;
        if (type == Double) return static_cast<int64_t>(d);
        return def;
    }

    bool asBool(bool def = false) const {
        return type == Bool ? b : def;
    }

    std::string toIdJson() const {
        if (type == Int) return std::to_string(i);
        if (type == String) {
            std::string out = "\"";
            for (unsigned char c : s) {
                if (c == '"') out += "\\\"";
                else if (c == '\\') out += "\\\\";
                else if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
            }
            out += "\"";
            return out;
        }
        return "null";
    }
};

class JParser {
public:
    explicit JParser(const std::string& src) : src_(src) {}

    bool parse(JVal& out) {
        skipWs();
        if (!parseVal(out, 0)) return false;
        skipWs();
        return pos_ == src_.size();
    }

private:
    const std::string& src_;
    size_t pos_ = 0;
    static constexpr int kMaxDepth = 64;

    void skipWs() {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool parseVal(JVal& out, int depth) {
        if (depth > kMaxDepth || pos_ >= src_.size()) return false;
        skipWs();
        if (pos_ >= src_.size()) return false;
        char c = src_[pos_];
        if (c == '{') return parseObj(out, depth + 1);
        if (c == '[') return parseArr(out, depth + 1);
        if (c == '"') {
            out = JVal{};
            out.type = JVal::String;
            return parseStr(out.s);
        }
        if (c == 't' && src_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = JVal{};
            out.type = JVal::Bool;
            out.b = true;
            return true;
        }
        if (c == 'f' && src_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = JVal{};
            out.type = JVal::Bool;
            out.b = false;
            return true;
        }
        if (c == 'n' && src_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = JVal{};
            out.type = JVal::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parseNum(out);
        }
        return false;
    }

    bool parseStr(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            unsigned char c = static_cast<unsigned char>(src_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char e = src_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > src_.size()) return false;
                        uint32_t cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = src_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                            else return false;
                        }
                        if (cp < 0x80) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        return false;
    }

    bool parseNum(JVal& out) {
        size_t start = pos_;
        bool isFloat = false;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) return false;
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            isFloat = true;
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) return false;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            isFloat = true;
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) return false;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        std::string numStr = src_.substr(start, pos_ - start);
        out = JVal{};
        if (isFloat) {
            out.type = JVal::Double;
            out.d = std::strtod(numStr.c_str(), nullptr);
        } else {
            out.type = JVal::Int;
            out.i = std::strtoll(numStr.c_str(), nullptr, 10);
        }
        return true;
    }

    bool parseArr(JVal& out, int depth) {
        ++pos_; // '['
        out = JVal{};
        out.type = JVal::Array;
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            JVal elem;
            if (!parseVal(elem, depth)) return false;
            out.arr.push_back(std::move(elem));
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                skipWs();
            } else if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return true;
            } else {
                return false;
            }
        }
        return false;
    }

    bool parseObj(JVal& out, int depth) {
        ++pos_; // '{'
        out = JVal{};
        out.type = JVal::Object;
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            skipWs();
            std::string key;
            if (!parseStr(key)) return false;
            skipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') return false;
            ++pos_;
            JVal val;
            if (!parseVal(val, depth)) return false;
            out.obj.emplace_back(std::move(key), std::move(val));
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                skipWs();
            } else if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return true;
            } else {
                return false;
            }
        }
        return false;
    }
};

std::string jsonStr(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

std::string posJson(const lsp::LspPosition& p) {
    return "{\"line\":" + std::to_string(p.line) + ",\"character\":" + std::to_string(p.character) + "}";
}

std::string rangeJson(const lsp::LspRange& r) {
    return "{\"start\":" + posJson(r.start) + ",\"end\":" + posJson(r.end) + "}";
}

std::string locationJson(const lsp::LspLocation& loc) {
    return "{\"uri\":" + jsonStr(loc.uri) + ",\"range\":" + rangeJson(loc.range) + "}";
}

std::string docSymbolJson(const lsp::DocumentSymbolInfo& sym) {
    std::ostringstream os;
    os << "{\"name\":" << jsonStr(sym.name);
    if (!sym.detail.empty()) os << ",\"detail\":" << jsonStr(sym.detail);
    os << ",\"kind\":" << static_cast<int>(sym.kind)
       << ",\"range\":" << rangeJson(sym.range)
       << ",\"selectionRange\":" << rangeJson(sym.selectionRange);
    if (!sym.children.empty()) {
        os << ",\"children\":[";
        for (size_t i = 0; i < sym.children.size(); ++i) {
            if (i > 0) os << ",";
            os << docSymbolJson(sym.children[i]);
        }
        os << "]";
    }
    os << "}";
    return os.str();
}

bool extractPos(const JVal* obj, lsp::LspPosition& out) {
    if (!obj || obj->type != JVal::Object) return false;
    const JVal* l = obj->get("line");
    const JVal* ch = obj->get("character");
    if (!l || !ch || l->asInt(-1) < 0 || ch->asInt(-1) < 0) return false;
    out.line = static_cast<size_t>(l->asInt());
    out.character = static_cast<size_t>(ch->asInt());
    return true;
}

bool extractRange(const JVal* obj, lsp::LspRange& out) {
    if (!obj || obj->type != JVal::Object) return false;
    return extractPos(obj->get("start"), out.start) && extractPos(obj->get("end"), out.end);
}

bool extractTextDocPos(const JVal* params, std::string& uri, lsp::LspPosition& pos) {
    if (!params) return false;
    const JVal* td = params->get("textDocument");
    const JVal* p = params->get("position");
    if (!td || !p) return false;
    uri = td->get("uri") ? td->get("uri")->asString() : "";
    if (uri.empty()) return false;
    return extractPos(p, pos);
}

std::string iequalsLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

DragonLspServer::DragonLspServer() {
    outputSink_ = [](const std::string& jsonBody) {
        std::cout << "Content-Length: " << jsonBody.size() << "\r\n\r\n" << jsonBody << std::flush;
    };
}

void DragonLspServer::emitMessage(const std::string& jsonBody) {
    if (outputSink_) {
        outputSink_(jsonBody);
    }
}

void DragonLspServer::sendResult(const std::string& idJson, const std::string& resultJson) {
    emitMessage("{\"jsonrpc\":\"2.0\",\"id\":" + idJson + ",\"result\":" + resultJson + "}");
}

void DragonLspServer::sendError(const std::string& idJson, int code, const std::string& message) {
    emitMessage("{\"jsonrpc\":\"2.0\",\"id\":" + idJson +
                ",\"error\":{\"code\":" + std::to_string(code) +
                ",\"message\":" + jsonStr(message) + "}}");
}

void DragonLspServer::sendNotification(const std::string& method, const std::string& paramsJson) {
    emitMessage("{\"jsonrpc\":\"2.0\",\"method\":" + jsonStr(method) +
                ",\"params\":" + paramsJson + "}");
}

void DragonLspServer::publishDiagnostics(const std::string& uri, const lsp::DocumentAnalysis& doc) {
    std::ostringstream os;
    os << "{\"uri\":" << jsonStr(uri) << ",\"version\":" << doc.version << ",\"diagnostics\":[";
    for (size_t i = 0; i < doc.diagnostics.size(); ++i) {
        if (i > 0) os << ",";
        const auto& d = doc.diagnostics[i];
        os << "{\"range\":" << rangeJson(d.range)
           << ",\"severity\":" << d.severity
           << ",\"code\":" << jsonStr(d.code)
           << ",\"source\":" << jsonStr(d.source)
           << ",\"message\":" << jsonStr(d.message) << "}";
    }
    os << "]}";
    sendNotification("textDocument/publishDiagnostics", os.str());
}

void DragonLspServer::clearDiagnostics(const std::string& uri) {
    sendNotification("textDocument/publishDiagnostics",
                     "{\"uri\":" + jsonStr(uri) + ",\"diagnostics\":[]}");
}

int DragonLspServer::run() {
    return run(std::cin, std::cout);
}

int DragonLspServer::run(std::istream& in, std::ostream& out) {
    auto prevSink = outputSink_;
    outputSink_ = [&out](const std::string& jsonBody) {
        out << "Content-Length: " << jsonBody.size() << "\r\n\r\n" << jsonBody << std::flush;
    };

    while (!exitRequested_) {
        std::string line;
        size_t contentLength = 0;
        bool hasContentLength = false;
        bool malformedHeader = false;

        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) break;

            auto colon = line.find(':');
            if (colon == std::string::npos) {
                malformedHeader = true;
                continue;
            }
            std::string key = iequalsLower(line.substr(0, colon));
            std::string val = line.substr(colon + 1);
            size_t first = val.find_first_not_of(" \t");
            val = (first == std::string::npos) ? "" : val.substr(first);
            if (key == "content-length") {
                if (val.empty() || !std::all_of(val.begin(), val.end(),
                                                [](unsigned char c) { return std::isdigit(c); })) {
                    malformedHeader = true;
                } else {
                    unsigned long long parsed = std::strtoull(val.c_str(), nullptr, 10);
                    if (parsed > kMaxMessageBytes) {
                        std::cerr << "[dragon-lsp] Rejected oversized Content-Length: " << parsed << "\n";
                        malformedHeader = true;
                    } else {
                        contentLength = static_cast<size_t>(parsed);
                        hasContentLength = true;
                    }
                }
            }
        }

        if (!in.good() && !hasContentLength) {
            break;
        }
        if (malformedHeader || !hasContentLength) {
            if (contentLength > 0 && contentLength <= kMaxMessageBytes) {
                std::string discard(contentLength, '\0');
                in.read(&discard[0], static_cast<std::streamsize>(contentLength));
            }
            sendError("null", -32700, "Malformed or oversized LSP header");
            continue;
        }
        if (contentLength == 0) {
            continue;
        }

        std::string body(contentLength, '\0');
        in.read(&body[0], static_cast<std::streamsize>(contentLength));
        if (static_cast<size_t>(in.gcount()) != contentLength) {
            std::cerr << "[dragon-lsp] Incomplete LSP message body on EOF\n";
            break;
        }

        handleMessage(body);
    }

    outputSink_ = std::move(prevSink);
    return exitCode_;
}

std::string DragonLspServer::handleMessage(const std::string& jsonBody, std::ostream& out) {
    std::string captured;
    auto prevSink = outputSink_;
    outputSink_ = [&out, &captured](const std::string& body) {
        captured = body;
        out << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
    };
    handleMessage(jsonBody);
    outputSink_ = std::move(prevSink);
    return captured;
}

void DragonLspServer::handleMessage(const std::string& jsonBody) {
    if (jsonBody.size() > kMaxMessageBytes) {
        sendError("null", -32600, "Message exceeds maximum allowed size");
        return;
    }

    JVal root;
    JParser parser(jsonBody);
    if (!parser.parse(root) || root.type != JVal::Object) {
        sendError("null", -32700, "Parse error: invalid JSON");
        return;
    }

    const JVal* idVal = root.get("id");
    bool hasId = (idVal != nullptr && idVal->type != JVal::Null);
    std::string idJson = hasId ? idVal->toIdJson() : "null";

    const JVal* methodVal = root.get("method");
    if (!methodVal || methodVal->type != JVal::String || methodVal->s.empty()) {
        if (hasId) {
            sendError(idJson, -32600, "Invalid Request: missing 'method'");
        }
        return;
    }
    const std::string& method = methodVal->s;
    const JVal* params = root.get("params");

    if (hasId && cancelledIds_.erase(idJson) > 0) {
        sendError(idJson, -32800, "Request cancelled");
        return;
    }

    if (method == "$/cancelRequest") {
        if (params && params->get("id")) {
            cancelledIds_.insert(params->get("id")->toIdJson());
        }
        return;
    }

    if (method == "initialize") {
        encoding_ = lsp::PositionEncoding::Utf16;
        std::string encStr = "utf-16";
        snippetSupport_ = false;

        if (params) {
            if (const JVal* caps = params->get("capabilities")) {
                if (const JVal* gen = caps->get("general")) {
                    if (const JVal* encs = gen->get("positionEncodings")) {
                        if (encs->type == JVal::Array) {
                            for (const auto& e : encs->arr) {
                                if (e.asString() == "utf-8") {
                                    encoding_ = lsp::PositionEncoding::Utf8;
                                    encStr = "utf-8";
                                    break;
                                }
                            }
                        }
                    }
                }
                if (const JVal* td = caps->get("textDocument")) {
                    if (const JVal* comp = td->get("completion")) {
                        if (const JVal* ci = comp->get("completionItem")) {
                            snippetSupport_ = ci->get("snippetSupport") && ci->get("snippetSupport")->asBool(false);
                        }
                    }
                }
            }

            std::string rootUri;
            if (const JVal* ru = params->get("rootUri")) rootUri = ru->asString();
            if (rootUri.empty() && params->get("rootPath")) {
                std::string rp = params->get("rootPath")->asString();
                if (!rp.empty()) rootUri = lsp::pathToUri(rp);
            }
            if (rootUri.empty() && params->get("workspaceFolders")) {
                const JVal* wf = params->get("workspaceFolders");
                if (wf->type == JVal::Array && !wf->arr.empty() && wf->arr[0].get("uri")) {
                    rootUri = wf->arr[0].get("uri")->asString();
                }
            }
            if (!rootUri.empty()) {
                workspace_.setRootUri(rootUri, encoding_);
            }
        }

        std::ostringstream res;
        res << "{\"capabilities\":{"
            << "\"positionEncoding\":" << jsonStr(encStr) << ","
            << "\"textDocumentSync\":{\"openClose\":true,\"change\":2,\"save\":{\"includeText\":false}},"
            << "\"completionProvider\":{\"resolveProvider\":false,\"triggerCharacters\":[\".\",\"\\\"\",\"/\"]},"
            << "\"hoverProvider\":true,"
            << "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]},"
            << "\"definitionProvider\":true,"
            << "\"referencesProvider\":true,"
            << "\"documentHighlightProvider\":true,"
            << "\"documentSymbolProvider\":true,"
            << "\"workspaceSymbolProvider\":true,"
            << "\"semanticTokensProvider\":{\"legend\":{"
            << "\"tokenTypes\":[\"namespace\",\"type\",\"class\",\"struct\",\"parameter\",\"variable\",\"property\",\"function\",\"method\",\"keyword\",\"string\",\"number\",\"operator\"],"
            << "\"tokenModifiers\":[\"declaration\",\"readonly\",\"defaultLibrary\"]"
            << "},\"full\":true},"
            << "\"renameProvider\":{\"prepareProvider\":true},"
            << "\"codeActionProvider\":{\"codeActionKinds\":[\"quickfix\"]}"
            << "},\"serverInfo\":{\"name\":\"dragon-lsp\",\"version\":\"0.4.0\"}}";
        sendResult(idJson, res.str());
        return;
    }

    if (method == "initialized") {
        initialized_ = true;
        return;
    }

    if (method == "shutdown") {
        shutdownRequested_ = true;
        sendResult(idJson, "null");
        return;
    }

    if (method == "exit") {
        exitRequested_ = true;
        exitCode_ = shutdownRequested_ ? 0 : 1;
        return;
    }

    if (method == "workspace/didChangeConfiguration") {
        return;
    }

    if (method == "workspace/didChangeWatchedFiles") {
        if (params && params->get("changes") && params->get("changes")->type == JVal::Array) {
            for (const auto& ch : params->get("changes")->arr) {
                std::string uri = ch.get("uri") ? ch.get("uri")->asString() : "";
                int type = ch.get("type") ? static_cast<int>(ch.get("type")->asInt(2)) : 2;
                if (!uri.empty()) {
                    workspace_.handleWatchedFileChange(uri, type, encoding_);
                }
            }
        }
        return;
    }

    if (method == "textDocument/didOpen") {
        if (!params) return;
        const JVal* td = params->get("textDocument") ? params->get("textDocument") : params;
        std::string uri = td->get("uri") ? td->get("uri")->asString() : "";
        std::string text = td->get("text") ? td->get("text")->asString() : "";
        int64_t ver = td->get("version") ? td->get("version")->asInt(0) : 0;
        if (uri.empty()) return;
        openTexts_[uri] = text;
        docVersions_[uri] = ver;
        auto doc = workspace_.openDocument(uri, text, ver, encoding_);
        if (doc) publishDiagnostics(uri, *doc);
        return;
    }

    if (method == "textDocument/didChange") {
        if (!params) return;
        const JVal* td = params->get("textDocument");
        const JVal* changes = params->get("contentChanges");
        if (!td || !changes || changes->type != JVal::Array) {
            // Legacy flat params fallback
            std::string uri = params->get("uri") ? params->get("uri")->asString() : "";
            std::string text = params->get("text") ? params->get("text")->asString() : "";
            if (!uri.empty()) {
                openTexts_[uri] = text;
                auto doc = workspace_.updateDocument(uri, text, 0, encoding_);
                if (doc) publishDiagnostics(uri, *doc);
            }
            return;
        }
        std::string uri = td->get("uri") ? td->get("uri")->asString() : "";
        int64_t ver = td->get("version") ? td->get("version")->asInt(0) : 0;
        if (uri.empty()) return;

        auto vIt = docVersions_.find(uri);
        if (vIt != docVersions_.end() && ver > 0 && ver < vIt->second) {
            return; // ignore stale version
        }
        docVersions_[uri] = ver;

        std::string text = openTexts_[uri];
        for (const auto& ch : changes->arr) {
            std::string newText = ch.get("text") ? ch.get("text")->asString() : "";
            lsp::LspRange rng;
            if (ch.get("range") && extractRange(ch.get("range"), rng)) {
                text = lsp::applyIncrementalEdit(text, rng, newText, encoding_);
            } else {
                text = std::move(newText);
            }
        }
        openTexts_[uri] = text;
        auto doc = workspace_.updateDocument(uri, text, ver, encoding_);
        if (doc) publishDiagnostics(uri, *doc);
        return;
    }

    if (method == "textDocument/didClose") {
        if (!params) return;
        const JVal* td = params->get("textDocument") ? params->get("textDocument") : params;
        std::string uri = td->get("uri") ? td->get("uri")->asString() : "";
        if (!uri.empty()) {
            openTexts_.erase(uri);
            docVersions_.erase(uri);
            workspace_.closeDocument(uri, encoding_);
            clearDiagnostics(uri);
        }
        return;
    }

    // Requests requiring an id
    if (method == "textDocument/completion") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos)) {
            sendError(idJson, -32602, "Invalid params for textDocument/completion");
            return;
        }
        auto items = workspace_.complete(uri, pos, encoding_, snippetSupport_);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) os << ",";
            const auto& c = items[i];
            os << "{\"label\":" << jsonStr(c.label)
               << ",\"kind\":" << static_cast<int>(c.kind);
            if (!c.detail.empty()) os << ",\"detail\":" << jsonStr(c.detail);
            if (!c.documentation.empty()) {
                os << ",\"documentation\":{\"kind\":\"markdown\",\"value\":" << jsonStr(c.documentation) << "}";
            }
            if (!c.insertText.empty()) {
                os << ",\"insertText\":" << jsonStr(c.insertText)
                   << ",\"insertTextFormat\":" << c.insertTextFormat;
            }
            if (!c.sortText.empty()) os << ",\"sortText\":" << jsonStr(c.sortText);
            os << "}";
        }
        os << "]";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/hover") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos)) {
            sendError(idJson, -32602, "Invalid params for textDocument/hover");
            return;
        }
        auto h = workspace_.hover(uri, pos, encoding_);
        if (!h.found) {
            sendResult(idJson, "null");
            return;
        }
        std::string res = "{\"contents\":{\"kind\":\"markdown\",\"value\":" + jsonStr(h.markdown) +
                          "},\"range\":" + rangeJson(h.range) + "}";
        sendResult(idJson, res);
        return;
    }

    if (method == "textDocument/signatureHelp") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos)) {
            sendError(idJson, -32602, "Invalid params for textDocument/signatureHelp");
            return;
        }
        auto sh = workspace_.signatureHelp(uri, pos, encoding_);
        if (!sh.found) {
            sendResult(idJson, "null");
            return;
        }
        std::ostringstream os;
        os << "{\"signatures\":[";
        for (size_t i = 0; i < sh.signatures.size(); ++i) {
            if (i > 0) os << ",";
            const auto& s = sh.signatures[i];
            os << "{\"label\":" << jsonStr(s.label);
            if (!s.documentation.empty()) os << ",\"documentation\":" << jsonStr(s.documentation);
            os << ",\"parameters\":[";
            for (size_t j = 0; j < s.parameters.size(); ++j) {
                if (j > 0) os << ",";
                os << "{\"label\":" << jsonStr(s.parameters[j].label) << "}";
            }
            os << "]}";
        }
        os << "],\"activeSignature\":" << sh.activeSignature
           << ",\"activeParameter\":" << sh.activeParameter << "}";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/definition") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos)) {
            sendError(idJson, -32602, "Invalid params for textDocument/definition");
            return;
        }
        auto locs = workspace_.definition(uri, pos, encoding_);
        if (locs.empty()) {
            sendResult(idJson, "null");
            return;
        }
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < locs.size(); ++i) {
            if (i > 0) os << ",";
            os << locationJson(locs[i]);
        }
        os << "]";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/references") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos)) {
            sendError(idJson, -32602, "Invalid params for textDocument/references");
            return;
        }
        bool includeDecl = true;
        if (params && params->get("context") && params->get("context")->get("includeDeclaration")) {
            includeDecl = params->get("context")->get("includeDeclaration")->asBool(true);
        }
        auto locs = workspace_.references(uri, pos, includeDecl, encoding_);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < locs.size(); ++i) {
            if (i > 0) os << ",";
            os << locationJson(locs[i]);
        }
        os << "]";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/documentHighlight") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos)) {
            sendError(idJson, -32602, "Invalid params for textDocument/documentHighlight");
            return;
        }
        auto hs = workspace_.documentHighlight(uri, pos, encoding_);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < hs.size(); ++i) {
            if (i > 0) os << ",";
            os << "{\"range\":" << rangeJson(hs[i].range) << ",\"kind\":" << hs[i].kind << "}";
        }
        os << "]";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/documentSymbol") {
        const JVal* td = (params && params->get("textDocument")) ? params->get("textDocument") : params;
        if (!td || !td->get("uri")) {
            sendError(idJson, -32602, "Invalid params for textDocument/documentSymbol");
            return;
        }
        std::string uri = td->get("uri")->asString();
        auto syms = workspace_.documentSymbols(uri, encoding_);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < syms.size(); ++i) {
            if (i > 0) os << ",";
            os << docSymbolJson(syms[i]);
        }
        os << "]";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "workspace/symbol") {
        std::string query = (params && params->get("query")) ? params->get("query")->asString() : "";
        auto syms = workspace_.workspaceSymbols(query, encoding_);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < syms.size(); ++i) {
            if (i > 0) os << ",";
            os << "{\"name\":" << jsonStr(syms[i].name)
               << ",\"kind\":" << static_cast<int>(syms[i].kind)
               << ",\"location\":" << locationJson(syms[i].location);
            if (!syms[i].containerName.empty()) {
                os << ",\"containerName\":" << jsonStr(syms[i].containerName);
            }
            os << "}";
        }
        os << "]";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/semanticTokens/full") {
        if (!params || !params->get("textDocument") || !params->get("textDocument")->get("uri")) {
            sendError(idJson, -32602, "Invalid params for textDocument/semanticTokens/full");
            return;
        }
        std::string uri = params->get("textDocument")->get("uri")->asString();
        auto tokens = workspace_.semanticTokens(uri, encoding_);
        std::ostringstream os;
        os << "{\"data\":[";
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (i > 0) os << ",";
            os << tokens[i];
        }
        os << "]}";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/prepareRename") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos)) {
            sendError(idJson, -32602, "Invalid params for textDocument/prepareRename");
            return;
        }
        auto pr = workspace_.prepareRename(uri, pos, encoding_);
        if (!pr.canRename) {
            sendError(idJson, -32602, pr.reason.empty() ? "Cannot rename symbol" : pr.reason);
            return;
        }
        sendResult(idJson, "{\"range\":" + rangeJson(pr.range) +
                               ",\"placeholder\":" + jsonStr(pr.placeholder) + "}");
        return;
    }

    if (method == "textDocument/rename") {
        std::string uri;
        lsp::LspPosition pos;
        if (!extractTextDocPos(params, uri, pos) || !params->get("newName")) {
            sendError(idJson, -32602, "Invalid params for textDocument/rename");
            return;
        }
        std::string newName = params->get("newName")->asString();
        auto rn = workspace_.rename(uri, pos, newName, encoding_);
        if (!rn.ok) {
            sendError(idJson, -32602, rn.errorMessage);
            return;
        }
        std::ostringstream os;
        os << "{\"changes\":{";
        bool firstDoc = true;
        for (const auto& kv : rn.changes) {
            if (!firstDoc) os << ",";
            firstDoc = false;
            os << jsonStr(kv.first) << ":[";
            for (size_t i = 0; i < kv.second.size(); ++i) {
                if (i > 0) os << ",";
                os << "{\"range\":" << rangeJson(kv.second[i].range)
                   << ",\"newText\":" << jsonStr(kv.second[i].newText) << "}";
            }
            os << "]";
        }
        os << "}}";
        sendResult(idJson, os.str());
        return;
    }

    if (method == "textDocument/codeAction") {
        if (!params || !params->get("textDocument") || !params->get("textDocument")->get("uri")) {
            sendError(idJson, -32602, "Invalid params for textDocument/codeAction");
            return;
        }
        std::string uri = params->get("textDocument")->get("uri")->asString();
        lsp::LspRange rng;
        if (params->get("range")) extractRange(params->get("range"), rng);
        auto acts = workspace_.codeActions(uri, rng, {}, encoding_);
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < acts.size(); ++i) {
            if (i > 0) os << ",";
            os << "{\"title\":" << jsonStr(acts[i].title)
               << ",\"kind\":" << jsonStr(acts[i].kind)
               << ",\"edit\":{\"changes\":{" << jsonStr(acts[i].uri) << ":[";
            for (size_t j = 0; j < acts[i].edits.size(); ++j) {
                if (j > 0) os << ",";
                os << "{\"range\":" << rangeJson(acts[i].edits[j].range)
                   << ",\"newText\":" << jsonStr(acts[i].edits[j].newText) << "}";
            }
            os << "]}}}";
        }
        os << "]";
        sendResult(idJson, os.str());
        return;
    }

    if (hasId) {
        sendError(idJson, -32601, "Method not found: " + method);
    }
}

} // namespace dragon
