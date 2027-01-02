#include "stdlib_system.h"

#include "interpreter.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#  ifdef DRAGON_HAS_WINHTTP
#    include <winhttp.h>
#  endif
#else
#  include <arpa/inet.h>
#  include <errno.h>
#  include <fcntl.h>
#  include <netdb.h>
#  include <poll.h>
#  include <signal.h>
#  include <sys/socket.h>
#  include <sys/types.h>
#  include <sys/wait.h>
#  include <unistd.h>
extern char** environ;
#endif

#ifdef DRAGON_HAS_CURL
#  include <curl/curl.h>
#endif

namespace fs = std::filesystem;

namespace dragon {

namespace {

constexpr size_t kMaxNetHandles = 64;
constexpr size_t kMaxNetBufferBytes = 4ULL * 1024ULL * 1024ULL;
constexpr int64_t kDefaultNetTimeoutMs = 5000;
constexpr int64_t kMaxNetTimeoutMs = 60000;

constexpr size_t kDefaultHttpMaxBytes = 4ULL * 1024ULL * 1024ULL;
constexpr size_t kMaxHttpMaxBytes = 16ULL * 1024ULL * 1024ULL;
constexpr int64_t kDefaultHttpTimeoutMs = 10000;
constexpr int64_t kMaxHttpTimeoutMs = 60000;
constexpr int64_t kDefaultHttpMaxRedirects = 5;
constexpr int64_t kMaxHttpMaxRedirects = 10;

constexpr int64_t kMaxSleepMs = 10000;
constexpr int64_t kDefaultProcTimeoutMs = 5000;
constexpr int64_t kMaxProcTimeoutMs = 60000;
constexpr size_t kDefaultProcMaxBytes = 1024ULL * 1024ULL;
constexpr size_t kMaxProcMaxBytes = 4ULL * 1024ULL * 1024ULL;

template <typename Fn>
void addSysFn(const ModulePtr& mod, const std::string& name, size_t minA, size_t maxA, Fn&& fn) {
    mod->exports[name] = Value(std::make_shared<BuiltinFunction>(name, minA, maxA, std::forward<Fn>(fn)));
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool isValidUtf8Str(const std::string& s) {
    const auto* data = reinterpret_cast<const uint8_t*>(s.data());
    size_t len = s.size();
    size_t i = 0;
    while (i < len) {
        uint8_t b = data[i];
        if (b <= 0x7F) {
            i++;
        } else if ((b & 0xE0) == 0xC0) {
            if (i + 1 >= len) return false;
            uint8_t c1 = data[i + 1];
            if ((c1 & 0xC0) != 0x80) return false;
            uint32_t cp = ((b & 0x1F) << 6) | (c1 & 0x3F);
            if (cp < 0x80) return false;
            i += 2;
        } else if ((b & 0xF0) == 0xE0) {
            if (i + 2 >= len) return false;
            uint8_t c1 = data[i + 1], c2 = data[i + 2];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
            uint32_t cp = ((b & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
            i += 3;
        } else if ((b & 0xF8) == 0xF0) {
            if (i + 3 >= len) return false;
            uint8_t c1 = data[i + 1], c2 = data[i + 2], c3 = data[i + 3];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
            uint32_t cp = ((b & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

std::vector<uint8_t> extractBytePayload(const Value& v, size_t maxBytes, const char* fnName, const SourceSpan& sp) {
    if (v.isString()) {
        const auto& s = v.asString();
        if (s.size() > maxBytes) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() payload exceeds size limit");
        }
        return std::vector<uint8_t>(s.begin(), s.end());
    }
    if (v.isList()) {
        const auto& vec = *v.asList();
        if (vec.size() > maxBytes) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() payload exceeds size limit");
        }
        std::vector<uint8_t> out;
        out.reserve(vec.size());
        for (const auto& el : vec) {
            if (!el.isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() byte list elements must be ints");
            }
            int64_t b = el.asInt();
            if (b < 0 || b > 255) {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() byte value out of range 0..255");
            }
            out.push_back(static_cast<uint8_t>(b));
        }
        return out;
    }
    throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() expects string or byte list");
}

Value bytesListValue(const std::vector<uint8_t>& bytes) {
    auto list = std::make_shared<std::vector<Value>>();
    list->reserve(bytes.size());
    for (uint8_t b : bytes) {
        list->push_back(Value(static_cast<int64_t>(b)));
    }
    return Value(list);
}

bool hostMatchesAllowlist(const std::string& host, const std::vector<std::string>& allowlist) {
    if (allowlist.empty()) return true;
    std::string h = toLowerAscii(host);
    for (const auto& allowed : allowlist) {
        if (toLowerAscii(allowed) == h) return true;
    }
    return false;
}

void requireNetPermission(const Interpreter& interp, const std::string& host, const char* fnName, const SourceSpan& sp) {
    const auto& perms = interp.config().permissions;
    if (!perms.allowNet) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() denied: network permission required (--allow-net)");
    }
    if (!host.empty() && !hostMatchesAllowlist(host, perms.netAllowHosts)) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() denied: host '" + host + "' is not in --allow-net-host allowlist");
    }
}

void requireHttpPermission(const Interpreter& interp, const std::string& host, const char* fnName, const SourceSpan& sp) {
    const auto& perms = interp.config().permissions;
    if (!perms.allowHttp) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() denied: HTTP permission required (--allow-http)");
    }
    if (!host.empty() && !hostMatchesAllowlist(host, perms.httpAllowHosts)) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() denied: host '" + host + "' is not in --allow-http-host allowlist");
    }
}

// -------------------- Platform Socket Helpers & RAII Registry --------------------

#ifdef _WIN32
using SocketFd = SOCKET;
constexpr SocketFd kInvalidSocket = INVALID_SOCKET;
void ensureWinsock() {
    static std::once_flag once;
    std::call_once(once, []() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    });
}
void closeNativeSocket(SocketFd fd) {
    if (fd != kInvalidSocket) closesocket(fd);
}
#else
using SocketFd = int;
constexpr SocketFd kInvalidSocket = -1;
void ensureWinsock() {}
void closeNativeSocket(SocketFd fd) {
    if (fd >= 0) ::close(fd);
}
#endif

struct NetHandleEntry {
    SocketFd fd = kInvalidSocket;
    bool isListener = false;
    int64_t timeoutMs = kDefaultNetTimeoutMs;
};

struct NetRegistry {
    std::unordered_map<int64_t, NetHandleEntry> handles;
    int64_t nextId = 1;

    ~NetRegistry() {
        for (auto& kv : handles) {
            closeNativeSocket(kv.second.fd);
        }
        handles.clear();
    }
};

NetRegistry& getNetRegistry(Interpreter& interp) {
    if (!interp.netState()) {
        interp.netState() = std::make_shared<NetRegistry>();
    }
    return *std::static_pointer_cast<NetRegistry>(interp.netState());
}

void setSocketNonBlocking(SocketFd fd, bool nb) {
#ifdef _WIN32
    u_long mode = nb ? 1UL : 0UL;
    ioctlsocket(fd, FIONBIO, &mode);
#else
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, nb ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
    }
#endif
}

void setSocketTimeoutOpt(SocketFd fd, int64_t timeoutMs) {
#ifdef _WIN32
    DWORD tv = static_cast<DWORD>(timeoutMs);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    struct timeval tv{};
    tv.tv_sec = static_cast<time_t>(timeoutMs / 1000);
    tv.tv_usec = static_cast<suseconds_t>((timeoutMs % 1000) * 1000);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
#endif
}

int pollSocket(SocketFd fd, bool forWrite, int64_t timeoutMs) {
#ifdef _WIN32
    WSAPOLLFD pfd{};
    pfd.fd = fd;
    pfd.events = forWrite ? POLLOUT : POLLIN;
    return WSAPoll(&pfd, 1, static_cast<int>(timeoutMs));
#else
    struct pollfd pfd{};
    pfd.fd = fd;
    pfd.events = forWrite ? POLLOUT : POLLIN;
    int rc = 0;
    do {
        rc = ::poll(&pfd, 1, static_cast<int>(timeoutMs));
    } while (rc < 0 && errno == EINTR);
    return rc;
#endif
}

int64_t parseTimeoutMs(const Value& v, int64_t maxMs, const char* fnName, const SourceSpan& sp) {
    if (!v.isInt() || v.asInt() < 1 || v.asInt() > maxMs) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() timeout_ms must be int in 1.." + std::to_string(maxMs));
    }
    return v.asInt();
}

// -------------------- HTTP URL & Header Helpers --------------------

struct ParsedHttpUrl {
    std::string scheme;
    std::string host;
    uint16_t port = 80;
    std::string pathAndQuery;
};

ParsedHttpUrl parseHttpUrl(const std::string& url, const char* fnName, const SourceSpan& sp) {
    if (url.empty() || url.size() > 8192) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() invalid URL length");
    }
    for (unsigned char c : url) {
        if (c < 0x20 || c == 0x7F || c == ' ') {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() URL contains invalid control/space character");
        }
    }
    size_t schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() URL missing scheme");
    }
    std::string scheme = toLowerAscii(url.substr(0, schemeEnd));
    if (scheme != "http" && scheme != "https") {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() unsupported URL scheme '" + scheme + "' (only http/https allowed)");
    }
    size_t authStart = schemeEnd + 3;
    size_t pathStart = url.find_first_of("/?#", authStart);
    std::string authority = (pathStart == std::string::npos) ? url.substr(authStart) : url.substr(authStart, pathStart - authStart);
    std::string pathAndQuery = (pathStart == std::string::npos) ? "/" : url.substr(pathStart);
    if (authority.empty()) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() URL missing host");
    }
    if (authority.find('@') != std::string::npos) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() embedded URL userinfo is not allowed");
    }
    std::string host = authority;
    uint16_t port = (scheme == "https") ? 443 : 80;
    if (!authority.empty() && authority[0] == '[') {
        size_t rb = authority.find(']');
        if (rb == std::string::npos) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() invalid IPv6 host in URL");
        }
        host = authority.substr(1, rb - 1);
        if (rb + 1 < authority.size()) {
            if (authority[rb + 1] != ':') {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() invalid port syntax in URL");
            }
            std::string portStr = authority.substr(rb + 2);
            if (portStr.empty()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() empty port in URL");
            int p = std::stoi(portStr);
            if (p < 1 || p > 65535) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() port out of range");
            port = static_cast<uint16_t>(p);
        }
    } else {
        size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            host = authority.substr(0, colon);
            std::string portStr = authority.substr(colon + 1);
            if (portStr.empty()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() empty port in URL");
            for (char ch : portStr) {
                if (!std::isdigit(static_cast<unsigned char>(ch))) {
                    throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() invalid port in URL");
                }
            }
            long p = std::stol(portStr);
            if (p < 1 || p > 65535) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() port out of range");
            port = static_cast<uint16_t>(p);
        }
    }
    if (host.empty()) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() URL host is empty");
    }
    return ParsedHttpUrl{scheme, host, port, pathAndQuery};
}

std::string resolveRedirectUrl(const std::string& baseUrl, const std::string& location, const char* fnName, const SourceSpan& sp) {
    if (location.find("://") != std::string::npos) {
        return location;
    }
    ParsedHttpUrl base = parseHttpUrl(baseUrl, fnName, sp);
    std::string portPart;
    if ((base.scheme == "http" && base.port != 80) || (base.scheme == "https" && base.port != 443)) {
        portPart = ":" + std::to_string(base.port);
    }
    std::string hostPart = (base.host.find(':') != std::string::npos) ? ("[" + base.host + "]") : base.host;
    if (!location.empty() && location[0] == '/') {
        return base.scheme + "://" + hostPart + portPart + location;
    }
    return base.scheme + "://" + hostPart + portPart + "/" + location;
}

void validateHeaderKV(const std::string& k, const std::string& v, const char* fnName, const SourceSpan& sp) {
    if (k.empty()) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() header name cannot be empty");
    }
    for (unsigned char c : k) {
        if (c <= 0x20 || c >= 0x7F || c == ':') {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() invalid character in header name");
        }
    }
    for (unsigned char c : v) {
        if (c == '\r' || c == '\n' || c == '\0') {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() invalid control character in header value");
        }
    }
}

#ifdef DRAGON_HAS_CURL
struct CurlWriteCtx {
    std::vector<uint8_t> body;
    size_t maxBytes = kDefaultHttpMaxBytes;
    bool overflow = false;
};

size_t curlWriteCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<CurlWriteCtx*>(userdata);
    size_t total = size * nmemb;
    if (total > ctx->maxBytes || ctx->body.size() + total > ctx->maxBytes) {
        ctx->overflow = true;
        return 0;
    }
    ctx->body.insert(ctx->body.end(), reinterpret_cast<uint8_t*>(ptr), reinterpret_cast<uint8_t*>(ptr) + total);
    return total;
}

struct CurlHeaderCtx {
    std::unordered_map<std::string, std::string> headers;
    std::string location;
};

size_t curlHeaderCb(char* buffer, size_t size, size_t nitems, void* userdata) {
    size_t total = size * nitems;
    auto* ctx = static_cast<CurlHeaderCtx*>(userdata);
    std::string line(buffer, total);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    size_t colon = line.find(':');
    if (colon != std::string::npos) {
        std::string key = toLowerAscii(line.substr(0, colon));
        std::string val = line.substr(colon + 1);
        size_t first = val.find_first_not_of(" \t");
        val = (first == std::string::npos) ? "" : val.substr(first);
        if (key == "location") ctx->location = val;
        if (ctx->headers.size() < 256) {
            auto it = ctx->headers.find(key);
            if (it == ctx->headers.end()) {
                ctx->headers[key] = val;
            } else {
                it->second += ", " + val;
            }
        }
    }
    return total;
}
#endif

Value executeHttpRequest(Interpreter& interp,
                         const std::string& method,
                         const std::string& initialUrl,
                         const Value* optionsVal,
                         const char* fnName,
                         const SourceSpan& sp) {
    std::string upperMethod = method;
    for (char& c : upperMethod) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (upperMethod != "GET" && upperMethod != "POST" && upperMethod != "PUT" &&
        upperMethod != "PATCH" && upperMethod != "DELETE" && upperMethod != "HEAD") {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() unsupported HTTP method: " + method);
    }

    int64_t timeoutMs = kDefaultHttpTimeoutMs;
    size_t maxBytes = kDefaultHttpMaxBytes;
    int64_t maxRedirects = kDefaultHttpMaxRedirects;
    bool followRedirects = true;
    std::vector<std::pair<std::string, std::string>> reqHeaders;
    std::vector<uint8_t> reqBody;
    bool hasBody = false;
    std::string caInfoPath;

    if (optionsVal && !optionsVal->isNull()) {
        if (!optionsVal->isMap()) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() options must be a map");
        }
        const auto& entries = optionsVal->asMap()->entries;
        auto getOpt = [&](const std::string& k) -> const Value* {
            auto it = entries.find(MapKey(k));
            return (it == entries.end()) ? nullptr : &it->second;
        };
        if (const Value* tv = getOpt("timeout_ms")) {
            timeoutMs = parseTimeoutMs(*tv, kMaxHttpTimeoutMs, fnName, sp);
        }
        if (const Value* mv = getOpt("max_bytes")) {
            if (!mv->isInt() || mv->asInt() < 1 || static_cast<size_t>(mv->asInt()) > kMaxHttpMaxBytes) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  std::string(fnName) + "() max_bytes must be int in 1.." + std::to_string(kMaxHttpMaxBytes));
            }
            maxBytes = static_cast<size_t>(mv->asInt());
        }
        if (const Value* fv = getOpt("follow_redirects")) {
            if (!fv->isBool()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() follow_redirects must be bool");
            followRedirects = fv->asBool();
        }
        if (const Value* rv = getOpt("max_redirects")) {
            if (!rv->isInt() || rv->asInt() < 0 || rv->asInt() > kMaxHttpMaxRedirects) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  std::string(fnName) + "() max_redirects must be int in 0.." + std::to_string(kMaxHttpMaxRedirects));
            }
            maxRedirects = rv->asInt();
        }
        if (const Value* hv = getOpt("headers")) {
            if (!hv->isMap()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() headers must be a map");
            for (const auto& kv : hv->asMap()->entries) {
                if (!std::holds_alternative<std::string>(kv.first) || !kv.second.isString()) {
                    throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() headers must map string -> string");
                }
                const std::string& hdrName = std::get<std::string>(kv.first);
                validateHeaderKV(hdrName, kv.second.asString(), fnName, sp);
                reqHeaders.emplace_back(hdrName, kv.second.asString());
            }
        }
        if (const Value* bv = getOpt("body")) {
            if (!bv->isNull()) {
                reqBody = extractBytePayload(*bv, kMaxHttpMaxBytes, fnName, sp);
                hasBody = true;
            }
        }
        if (const Value* cv = getOpt("ca_info")) {
            if (!cv->isString() || cv->asString().empty()) {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() ca_info must be a non-empty file path");
            }
            std::error_code ec;
            fs::path canon = fs::weakly_canonical(fs::path(cv->asString()), ec);
            if (ec || !interp.moduleLoader().isPathAllowed(canon.string())) {
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() ca_info path denied");
            }
            caInfoPath = canon.string();
        }
    }

    std::string currentUrl = initialUrl;
    int64_t redirects = 0;

#ifdef DRAGON_HAS_CURL
    static std::once_flag curlInitOnce;
    std::call_once(curlInitOnce, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });

    while (true) {
        ParsedHttpUrl parsed = parseHttpUrl(currentUrl, fnName, sp);
        requireHttpPermission(interp, parsed.host, fnName, sp);

        CURL* curl = curl_easy_init();
        if (!curl) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() failed to initialize libcurl");
        }
        struct curl_slist* headerList = nullptr;
        auto cleanup = [&]() {
            if (headerList) curl_slist_free_all(headerList);
            curl_easy_cleanup(curl);
        };

        for (const auto& kv : reqHeaders) {
            std::string line = kv.first + ": " + kv.second;
            headerList = curl_slist_append(headerList, line.c_str());
        }

        CurlWriteCtx writeCtx;
        writeCtx.maxBytes = maxBytes;
        CurlHeaderCtx headerCtx;

        curl_easy_setopt(curl, CURLOPT_URL, currentUrl.c_str());
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, upperMethod.c_str());
        if (upperMethod == "HEAD") {
            curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
        }
        if (hasBody) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, reinterpret_cast<const char*>(reqBody.data()));
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(reqBody.size()));
        }
        if (headerList) {
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
        }
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        if (!caInfoPath.empty()) {
            curl_easy_setopt(curl, CURLOPT_CAINFO, caInfoPath.c_str());
        }
#ifdef CURLOPT_PROTOCOLS_STR
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#endif
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeoutMs));
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeoutMs));
        curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &writeCtx);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curlHeaderCb);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &headerCtx);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "Dragon-HTTP/0.3.0");

        CURLcode rc = curl_easy_perform(curl);
        if (writeCtx.overflow) {
            cleanup();
            throw DragonError(ErrorCategory::Runtime, sp,
                              std::string(fnName) + "() response body exceeded max_bytes limit (" + std::to_string(maxBytes) + ")");
        }
        if (rc != CURLE_OK) {
            std::string err = curl_easy_strerror(rc);
            cleanup();
            throw DragonError(ErrorCategory::Runtime, sp,
                              std::string(fnName) + "() request failed: " + err);
        }
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        cleanup();

        if (followRedirects && (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) &&
            !headerCtx.location.empty()) {
            if (redirects >= maxRedirects) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  std::string(fnName) + "() exceeded max_redirects (" + std::to_string(maxRedirects) + ")");
            }
            redirects++;
            currentUrl = resolveRedirectUrl(currentUrl, headerCtx.location, fnName, sp);
            if (status == 303 || ((status == 301 || status == 302) && upperMethod == "POST")) {
                upperMethod = "GET";
                hasBody = false;
                reqBody.clear();
            }
            continue;
        }

        auto resMap = std::make_shared<MapData>();
        resMap->entries[MapKey(std::string("status"))] = Value(static_cast<int64_t>(status));
        auto hdrMap = std::make_shared<MapData>();
        for (const auto& kv : headerCtx.headers) {
            hdrMap->entries[MapKey(kv.first)] = Value(kv.second);
        }
        resMap->entries[MapKey(std::string("headers"))] = Value(hdrMap);
        std::string bodyStr(reinterpret_cast<const char*>(writeCtx.body.data()), writeCtx.body.size());
        resMap->entries[MapKey(std::string("body"))] = Value(isValidUtf8Str(bodyStr) ? bodyStr : std::string());
        resMap->entries[MapKey(std::string("bytes"))] = bytesListValue(writeCtx.body);
        resMap->entries[MapKey(std::string("url"))] = Value(currentUrl);
        return Value(resMap);
    }
#elif defined(DRAGON_HAS_WINHTTP)
    while (true) {
        ParsedHttpUrl parsed = parseHttpUrl(currentUrl, fnName, sp);
        requireHttpPermission(interp, parsed.host, fnName, sp);

        auto toWide = [](const std::string& s) -> std::wstring {
            if (s.empty()) return {};
            int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            std::wstring w(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
            return w;
        };

        HINTERNET hSession = WinHttpOpen(L"Dragon-HTTP/0.3.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() WinHttpOpen failed");
        DWORD tmo = static_cast<DWORD>(timeoutMs);
        WinHttpSetTimeouts(hSession, tmo, tmo, tmo, tmo);

        HINTERNET hConnect = WinHttpConnect(hSession, toWide(parsed.host).c_str(), parsed.port, 0);
        if (!hConnect) {
            WinHttpCloseHandle(hSession);
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() WinHttpConnect failed");
        }
        DWORD flags = (parsed.scheme == "https") ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConnect, toWide(upperMethod).c_str(),
                                            toWide(parsed.pathAndQuery).c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hReq) {
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() WinHttpOpenRequest failed");
        }
        DWORD disableRedir = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(hReq, WINHTTP_OPTION_DISABLE_FEATURE, &disableRedir, sizeof(disableRedir));

        std::wstring hdrBlock;
        for (const auto& kv : reqHeaders) {
            hdrBlock += toWide(kv.first + ": " + kv.second + "\r\n");
        }
        BOOL ok = WinHttpSendRequest(
            hReq,
            hdrBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdrBlock.c_str(),
            hdrBlock.empty() ? 0 : static_cast<DWORD>(hdrBlock.size()),
            hasBody && !reqBody.empty() ? reqBody.data() : WINHTTP_NO_REQUEST_DATA,
            hasBody ? static_cast<DWORD>(reqBody.size()) : 0,
            hasBody ? static_cast<DWORD>(reqBody.size()) : 0,
            0);
        if (ok) ok = WinHttpReceiveResponse(hReq, nullptr);
        if (!ok) {
            WinHttpCloseHandle(hReq);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() WinHTTP request failed");
        }

        DWORD status = 0, statusLen = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusLen, WINHTTP_NO_HEADER_INDEX);

        std::vector<uint8_t> body;
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            if (body.size() + avail > maxBytes) {
                WinHttpCloseHandle(hReq);
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() response exceeded max_bytes");
            }
            size_t oldSz = body.size();
            body.resize(oldSz + avail);
            DWORD readBytes = 0;
            if (!WinHttpReadData(hReq, body.data() + oldSz, avail, &readBytes)) break;
            body.resize(oldSz + readBytes);
        }
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        auto resMap = std::make_shared<MapData>();
        resMap->entries[MapKey(std::string("status"))] = Value(static_cast<int64_t>(status));
        resMap->entries[MapKey(std::string("headers"))] = Value(std::make_shared<MapData>());
        std::string bodyStr(reinterpret_cast<const char*>(body.data()), body.size());
        resMap->entries[MapKey(std::string("body"))] = Value(isValidUtf8Str(bodyStr) ? bodyStr : std::string());
        resMap->entries[MapKey(std::string("bytes"))] = bytesListValue(body);
        resMap->entries[MapKey(std::string("url"))] = Value(currentUrl);
        return Value(resMap);
    }
#else
    (void)timeoutMs;
    (void)maxBytes;
    (void)maxRedirects;
    (void)followRedirects;
    (void)caInfoPath;
    ParsedHttpUrl parsed = parseHttpUrl(currentUrl, fnName, sp);
    requireHttpPermission(interp, parsed.host, fnName, sp);
    throw DragonError(ErrorCategory::Runtime, sp,
                      std::string(fnName) + "() unavailable: Dragon was built without libcurl/WinHTTP");
#endif
}

} // namespace

bool populateSystemStdlibModule(Interpreter& interpreter,
                                const std::string& name,
                                const ModulePtr& mod,
                                const SourceSpan& span) {
    (void)interpreter;
    (void)span;

    if (name == "std/net") {
        ensureWinsock();

        addSysFn(mod, "resolve", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || args[0].asString().empty()) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.resolve() expects a non-empty hostname string");
            }
            const std::string& host = args[0].asString();
            requireNetPermission(interp, host, "net.resolve", sp);

            struct addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            struct addrinfo* res = nullptr;
            int rc = getaddrinfo(host.c_str(), nullptr, &hints, &res);
            if (rc != 0 || !res) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "net.resolve() failed for '" + host + "': " + gai_strerror(rc));
            }
            auto list = std::make_shared<std::vector<Value>>();
            for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
                char buf[INET6_ADDRSTRLEN] = {};
                void* addrPtr = nullptr;
                if (p->ai_family == AF_INET) {
                    addrPtr = &(reinterpret_cast<struct sockaddr_in*>(p->ai_addr)->sin_addr);
                } else if (p->ai_family == AF_INET6) {
                    addrPtr = &(reinterpret_cast<struct sockaddr_in6*>(p->ai_addr)->sin6_addr);
                }
                if (addrPtr && inet_ntop(p->ai_family, addrPtr, buf, sizeof(buf))) {
                    std::string ip(buf);
                    bool dup = false;
                    for (const auto& existing : *list) {
                        if (existing.asString() == ip) { dup = true; break; }
                    }
                    if (!dup) list->push_back(Value(ip));
                }
                if (list->size() >= 64) break;
            }
            freeaddrinfo(res);
            return Value(list);
        });

        addSysFn(mod, "connect", 2, 3, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || args[0].asString().empty() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.connect() expects (string, int[, int])");
            }
            const std::string& host = args[0].asString();
            int64_t port = args[1].asInt();
            if (port < 1 || port > 65535) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.connect() port must be in 1..65535");
            }
            int64_t timeoutMs = (args.size() == 3)
                                    ? parseTimeoutMs(args[2], kMaxNetTimeoutMs, "net.connect", sp)
                                    : kDefaultNetTimeoutMs;
            requireNetPermission(interp, host, "net.connect", sp);

            auto& reg = getNetRegistry(interp);
            if (reg.handles.size() >= kMaxNetHandles) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.connect() open handle limit (64) exceeded");
            }

            struct addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            struct addrinfo* res = nullptr;
            std::string portStr = std::to_string(port);
            int rc = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res);
            if (rc != 0 || !res) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "net.connect() DNS resolution failed for '" + host + "': " + gai_strerror(rc));
            }

            SocketFd fd = kInvalidSocket;
            bool connected = false;
            for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
                SocketFd cand = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
                if (cand == kInvalidSocket) continue;
                setSocketNonBlocking(cand, true);
                int crc = ::connect(cand, p->ai_addr, static_cast<int>(p->ai_addrlen));
                if (crc == 0) {
                    fd = cand;
                    connected = true;
                    break;
                }
#ifdef _WIN32
                bool inProgress = (WSAGetLastError() == WSAEWOULDBLOCK);
#else
                bool inProgress = (errno == EINPROGRESS);
#endif
                if (inProgress) {
                    int prc = pollSocket(cand, true, timeoutMs);
                    if (prc > 0) {
                        int err = 0;
                        socklen_t elen = sizeof(err);
                        if (getsockopt(cand, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &elen) == 0 && err == 0) {
                            fd = cand;
                            connected = true;
                            break;
                        }
                    }
                }
                closeNativeSocket(cand);
            }
            freeaddrinfo(res);
            if (!connected || fd == kInvalidSocket) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "net.connect() failed or timed out connecting to " + host + ":" + portStr);
            }
            setSocketNonBlocking(fd, false);
            setSocketTimeoutOpt(fd, timeoutMs);
            int64_t id = reg.nextId++;
            reg.handles[id] = NetHandleEntry{fd, false, timeoutMs};
            return Value(id);
        });

        addSysFn(mod, "listen", 2, 3, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.listen() expects (string, int[, int])");
            }
            std::string host = args[0].asString().empty() ? std::string("127.0.0.1") : args[0].asString();
            int64_t port = args[1].asInt();
            if (port < 0 || port > 65535) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.listen() port must be in 0..65535");
            }
            int backlog = 16;
            if (args.size() == 3) {
                if (!args[2].isInt() || args[2].asInt() < 1 || args[2].asInt() > 128) {
                    throw DragonError(ErrorCategory::Runtime, sp, "net.listen() backlog must be in 1..128");
                }
                backlog = static_cast<int>(args[2].asInt());
            }
            requireNetPermission(interp, host, "net.listen", sp);

            auto& reg = getNetRegistry(interp);
            if (reg.handles.size() >= kMaxNetHandles) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.listen() open handle limit (64) exceeded");
            }

            struct addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            hints.ai_flags = AI_PASSIVE;
            struct addrinfo* res = nullptr;
            std::string portStr = std::to_string(port);
            int rc = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res);
            if (rc != 0 || !res) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.listen() failed to resolve bind address");
            }
            SocketFd fd = kInvalidSocket;
            for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
                SocketFd cand = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
                if (cand == kInvalidSocket) continue;
                int one = 1;
                setsockopt(cand, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
                if (::bind(cand, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0 && ::listen(cand, backlog) == 0) {
                    fd = cand;
                    break;
                }
                closeNativeSocket(cand);
            }
            freeaddrinfo(res);
            if (fd == kInvalidSocket) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.listen() failed to bind/listen on " + host + ":" + portStr);
            }
            int64_t id = reg.nextId++;
            reg.handles[id] = NetHandleEntry{fd, true, kDefaultNetTimeoutMs};
            return Value(id);
        });

        addSysFn(mod, "listener_port", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "net.listener_port() expects listener handle");
            auto& reg = getNetRegistry(interp);
            auto it = reg.handles.find(args[0].asInt());
            if (it == reg.handles.end() || !it->second.isListener) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.listener_port() invalid or closed listener handle");
            }
            struct sockaddr_storage ss{};
            socklen_t len = sizeof(ss);
            if (getsockname(it->second.fd, reinterpret_cast<struct sockaddr*>(&ss), &len) != 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.listener_port() getsockname failed");
            }
            uint16_t port = 0;
            if (ss.ss_family == AF_INET) {
                port = ntohs(reinterpret_cast<struct sockaddr_in*>(&ss)->sin_port);
            } else if (ss.ss_family == AF_INET6) {
                port = ntohs(reinterpret_cast<struct sockaddr_in6*>(&ss)->sin6_port);
            }
            return Value(static_cast<int64_t>(port));
        });

        addSysFn(mod, "accept", 1, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "net.accept() expects listener handle");
            int64_t timeoutMs = (args.size() == 2)
                                    ? parseTimeoutMs(args[1], kMaxNetTimeoutMs, "net.accept", sp)
                                    : kDefaultNetTimeoutMs;
            requireNetPermission(interp, "", "net.accept", sp);
            auto& reg = getNetRegistry(interp);
            if (reg.handles.size() >= kMaxNetHandles) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.accept() open handle limit (64) exceeded");
            }
            auto it = reg.handles.find(args[0].asInt());
            if (it == reg.handles.end() || !it->second.isListener) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.accept() invalid or closed listener handle");
            }
            int prc = pollSocket(it->second.fd, false, timeoutMs);
            if (prc <= 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.accept() timed out waiting for connection");
            }
            SocketFd client = ::accept(it->second.fd, nullptr, nullptr);
            if (client == kInvalidSocket) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.accept() failed");
            }
            setSocketTimeoutOpt(client, kDefaultNetTimeoutMs);
            int64_t id = reg.nextId++;
            reg.handles[id] = NetHandleEntry{client, false, kDefaultNetTimeoutMs};
            return Value(id);
        });

        addSysFn(mod, "send", 2, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "net.send() expects (handle, string|bytes)");
            requireNetPermission(interp, "", "net.send", sp);
            auto& reg = getNetRegistry(interp);
            auto it = reg.handles.find(args[0].asInt());
            if (it == reg.handles.end() || it->second.isListener) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.send() invalid or closed socket handle");
            }
            std::vector<uint8_t> payload = extractBytePayload(args[1], kMaxNetBufferBytes, "net.send", sp);
            size_t sentTotal = 0;
            while (sentTotal < payload.size()) {
                int prc = pollSocket(it->second.fd, true, it->second.timeoutMs);
                if (prc <= 0) {
                    throw DragonError(ErrorCategory::Runtime, sp, "net.send() timed out");
                }
#ifdef _WIN32
                int n = ::send(it->second.fd, reinterpret_cast<const char*>(payload.data() + sentTotal),
                               static_cast<int>(payload.size() - sentTotal), 0);
#else
                ssize_t n = ::send(it->second.fd, payload.data() + sentTotal, payload.size() - sentTotal, 0);
#endif
                if (n <= 0) {
                    throw DragonError(ErrorCategory::Runtime, sp, "net.send() failed");
                }
                sentTotal += static_cast<size_t>(n);
            }
            return Value(static_cast<int64_t>(sentTotal));
        });

        addSysFn(mod, "recv", 2, 3, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv() expects (handle, int[, int])");
            }
            int64_t maxLen = args[1].asInt();
            if (maxLen < 1 || static_cast<size_t>(maxLen) > kMaxNetBufferBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv() max_bytes must be in 1..4194304");
            }
            requireNetPermission(interp, "", "net.recv", sp);
            auto& reg = getNetRegistry(interp);
            auto it = reg.handles.find(args[0].asInt());
            if (it == reg.handles.end() || it->second.isListener) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv() invalid or closed socket handle");
            }
            int64_t timeoutMs = (args.size() == 3)
                                    ? parseTimeoutMs(args[2], kMaxNetTimeoutMs, "net.recv", sp)
                                    : it->second.timeoutMs;
            int prc = pollSocket(it->second.fd, false, timeoutMs);
            if (prc == 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv() timed out");
            }
            if (prc < 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv() poll failed");
            }
            std::vector<uint8_t> buf(static_cast<size_t>(maxLen));
#ifdef _WIN32
            int n = ::recv(it->second.fd, reinterpret_cast<char*>(buf.data()), static_cast<int>(maxLen), 0);
#else
            ssize_t n = ::recv(it->second.fd, buf.data(), static_cast<size_t>(maxLen), 0);
#endif
            if (n < 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv() failed");
            }
            buf.resize(static_cast<size_t>(n));
            return bytesListValue(buf);
        });

        addSysFn(mod, "recv_text", 2, 3, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || !args[1].isInt()) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv_text() expects (handle, int[, int])");
            }
            int64_t maxLen = args[1].asInt();
            if (maxLen < 1 || static_cast<size_t>(maxLen) > kMaxNetBufferBytes) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv_text() max_bytes must be in 1..4194304");
            }
            requireNetPermission(interp, "", "net.recv_text", sp);
            auto& reg = getNetRegistry(interp);
            auto it = reg.handles.find(args[0].asInt());
            if (it == reg.handles.end() || it->second.isListener) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv_text() invalid or closed socket handle");
            }
            int64_t timeoutMs = (args.size() == 3)
                                    ? parseTimeoutMs(args[2], kMaxNetTimeoutMs, "net.recv_text", sp)
                                    : it->second.timeoutMs;
            int prc = pollSocket(it->second.fd, false, timeoutMs);
            if (prc == 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv_text() timed out");
            }
            if (prc < 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv_text() poll failed");
            }
            std::string buf(static_cast<size_t>(maxLen), '\0');
#ifdef _WIN32
            int n = ::recv(it->second.fd, &buf[0], static_cast<int>(maxLen), 0);
#else
            ssize_t n = ::recv(it->second.fd, &buf[0], static_cast<size_t>(maxLen), 0);
#endif
            if (n < 0) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv_text() failed");
            }
            buf.resize(static_cast<size_t>(n));
            if (!isValidUtf8Str(buf)) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.recv_text() received invalid UTF-8");
            }
            return Value(buf);
        });

        addSysFn(mod, "set_timeout", 2, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "net.set_timeout() expects (handle, int)");
            int64_t timeoutMs = parseTimeoutMs(args[1], kMaxNetTimeoutMs, "net.set_timeout", sp);
            auto& reg = getNetRegistry(interp);
            auto it = reg.handles.find(args[0].asInt());
            if (it == reg.handles.end()) {
                throw DragonError(ErrorCategory::Runtime, sp, "net.set_timeout() invalid or closed handle");
            }
            it->second.timeoutMs = timeoutMs;
            setSocketTimeoutOpt(it->second.fd, timeoutMs);
            return Value();
        });

        addSysFn(mod, "close", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "net.close() expects handle int");
            auto& reg = getNetRegistry(interp);
            auto it = reg.handles.find(args[0].asInt());
            if (it == reg.handles.end()) {
                return Value(false); // Safe idempotent repeated closure
            }
            closeNativeSocket(it->second.fd);
            reg.handles.erase(it);
            return Value(true);
        });
        return true;
    }

    if (name == "std/http") {
        addSysFn(mod, "request", 2, 3, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString() || !args[1].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp, "http.request() expects (method, url[, options])");
            }
            const Value* opts = (args.size() == 3) ? &args[2] : nullptr;
            return executeHttpRequest(interp, args[0].asString(), args[1].asString(), opts, "http.request", sp);
        });
        addSysFn(mod, "get", 1, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "http.get() expects (url[, options])");
            const Value* opts = (args.size() == 2) ? &args[1] : nullptr;
            return executeHttpRequest(interp, "GET", args[0].asString(), opts, "http.get", sp);
        });
        addSysFn(mod, "head", 1, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "http.head() expects (url[, options])");
            const Value* opts = (args.size() == 2) ? &args[1] : nullptr;
            return executeHttpRequest(interp, "HEAD", args[0].asString(), opts, "http.head", sp);
        });
        addSysFn(mod, "delete", 1, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, "http.delete() expects (url[, options])");
            const Value* opts = (args.size() == 2) ? &args[1] : nullptr;
            return executeHttpRequest(interp, "DELETE", args[0].asString(), opts, "http.delete", sp);
        });
        auto bodyMethod = [&](const char* method, const char* fnName) {
            addSysFn(mod, toLowerAscii(method), 2, 3, [method, fnName](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
                if (!args[0].isString()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() expects (url, body[, options])");
                auto optsMap = std::make_shared<MapData>();
                if (args.size() == 3) {
                    if (!args[2].isMap()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() options must be a map");
                    optsMap->entries = args[2].asMap()->entries;
                }
                optsMap->entries[MapKey(std::string("body"))] = args[1];
                Value optsVal(optsMap);
                return executeHttpRequest(interp, method, args[0].asString(), &optsVal, fnName, sp);
            });
        };
        bodyMethod("POST", "http.post");
        bodyMethod("PUT", "http.put");
        bodyMethod("PATCH", "http.patch");
        return true;
    }

    if (name == "std/system") {
        addSysFn(mod, "os", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
#if defined(__APPLE__)
            return Value(std::string("macos"));
#elif defined(_WIN32)
            return Value(std::string("windows"));
#elif defined(__linux__)
            return Value(std::string("linux"));
#else
            return Value(std::string("unknown"));
#endif
        });
        addSysFn(mod, "arch", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
#if defined(__aarch64__) || defined(_M_ARM64)
            return Value(std::string("arm64"));
#elif defined(__x86_64__) || defined(_M_X64)
            return Value(std::string("x86_64"));
#elif defined(__i386__) || defined(_M_IX86)
            return Value(std::string("x86"));
#else
            return Value(std::string("unknown"));
#endif
        });
        addSysFn(mod, "version", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
            return Value(std::string("0.3.0"));
        });
        addSysFn(mod, "cpu_count", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
            unsigned int hc = std::thread::hardware_concurrency();
            return Value(static_cast<int64_t>(hc > 0 ? hc : 1));
        });
        addSysFn(mod, "cwd", 0, 0, [](Interpreter& interp, const std::vector<Value>&, const SourceSpan& sp) -> Value {
            if (!interp.config().sandboxRoot.empty()) {
                return Value(std::string("."));
            }
            std::error_code ec;
            fs::path p = fs::current_path(ec);
            if (ec) throw DragonError(ErrorCategory::Runtime, sp, "system.cwd() failed: " + ec.message());
            return Value(p.string());
        });
        addSysFn(mod, "monotonic_ms", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now().time_since_epoch())
                          .count();
            return Value(static_cast<int64_t>(ms));
        });
        addSysFn(mod, "monotonic_ns", 0, 0, [](Interpreter&, const std::vector<Value>&, const SourceSpan&) -> Value {
            auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch())
                          .count();
            return Value(static_cast<int64_t>(ns));
        });
        addSysFn(mod, "sleep_ms", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || args[0].asInt() < 0 || args[0].asInt() > kMaxSleepMs) {
                throw DragonError(ErrorCategory::Runtime, sp, "system.sleep_ms() expects int in 0..10000");
            }
            int64_t remaining = args[0].asInt();
            while (remaining > 0) {
                if (interp.config().cancelFlag && interp.config().cancelFlag->load(std::memory_order_relaxed)) {
                    throw DragonError(ErrorCategory::Runtime, sp, "Task cancelled");
                }
                int64_t chunk = std::min<int64_t>(remaining, 20);
                std::this_thread::sleep_for(std::chrono::milliseconds(chunk));
                remaining -= chunk;
            }
            return Value();
        });
        addSysFn(mod, "env", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!interp.config().permissions.allowEnv) {
                throw DragonError(ErrorCategory::Runtime, sp, "system.env() denied: --allow-env permission required");
            }
            if (!args[0].isString() || args[0].asString().empty()) {
                throw DragonError(ErrorCategory::Runtime, sp, "system.env() expects non-empty variable name");
            }
            const char* val = std::getenv(args[0].asString().c_str());
            return val ? Value(std::string(val)) : Value();
        });
        addSysFn(mod, "env_keys", 0, 0, [](Interpreter& interp, const std::vector<Value>&, const SourceSpan& sp) -> Value {
            if (!interp.config().permissions.allowEnv) {
                throw DragonError(ErrorCategory::Runtime, sp, "system.env_keys() denied: --allow-env permission required");
            }
            std::vector<std::string> keys;
#ifndef _WIN32
            if (environ) {
                for (char** p = environ; *p != nullptr; ++p) {
                    std::string entry(*p);
                    size_t eq = entry.find('=');
                    if (eq != std::string::npos) keys.push_back(entry.substr(0, eq));
                    if (keys.size() >= 4096) break;
                }
            }
#else
            if (LPWCH envBlock = GetEnvironmentStringsW()) {
                for (LPWCH cur = envBlock; *cur != L'\0'; cur += wcslen(cur) + 1) {
                    std::wstring w(cur);
                    size_t eq = w.find(L'=');
                    if (eq != std::wstring::npos && eq > 0) {
                        int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(eq), nullptr, 0, nullptr, nullptr);
                        std::string k(static_cast<size_t>(n), '\0');
                        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(eq), &k[0], n, nullptr, nullptr);
                        keys.push_back(std::move(k));
                    }
                    if (keys.size() >= 4096) break;
                }
                FreeEnvironmentStringsW(envBlock);
            }
#endif
            std::sort(keys.begin(), keys.end());
            auto list = std::make_shared<std::vector<Value>>();
            list->reserve(keys.size());
            for (auto& k : keys) list->push_back(Value(std::move(k)));
            return Value(list);
        });
        return true;
    }

    if (name == "std/process") {
        addSysFn(mod, "run", 2, 3, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            const auto& perms = interp.config().permissions;
            if (!perms.allowProcess) {
                throw DragonError(ErrorCategory::Runtime, sp, "process.run() denied: --allow-process permission required");
            }
            if (!args[0].isString() || args[0].asString().empty() || !args[1].isList()) {
                throw DragonError(ErrorCategory::Runtime, sp, "process.run() expects (exe, args[, options])");
            }
            const std::string& exe = args[0].asString();
            if (!perms.processAllowlist.empty()) {
                bool allowed = false;
                std::error_code ec;
                fs::path exeCanon = fs::weakly_canonical(fs::path(exe), ec);
                for (const auto& entry : perms.processAllowlist) {
                    if (entry == exe) { allowed = true; break; }
                    fs::path allowCanon = fs::weakly_canonical(fs::path(entry), ec);
                    if (!ec && exeCanon == allowCanon) { allowed = true; break; }
                }
                if (!allowed) {
                    throw DragonError(ErrorCategory::Runtime, sp,
                                      "process.run() denied: executable '" + exe + "' not in --allow-exec allowlist");
                }
            }
            std::vector<std::string> procArgs;
            const auto& argList = *args[1].asList();
            if (argList.size() > 256) {
                throw DragonError(ErrorCategory::Runtime, sp, "process.run() argument count exceeds 256 limit");
            }
            for (const auto& a : argList) {
                if (!a.isString()) throw DragonError(ErrorCategory::Runtime, sp, "process.run() args must be strings");
                procArgs.push_back(a.asString());
            }

            int64_t timeoutMs = kDefaultProcTimeoutMs;
            size_t maxBytes = kDefaultProcMaxBytes;
            std::string cwdPath;
            std::vector<std::pair<std::string, std::string>> envPairs{{"PATH", "/usr/local/bin:/usr/bin:/bin"}};

            if (args.size() == 3 && !args[2].isNull()) {
                if (!args[2].isMap()) throw DragonError(ErrorCategory::Runtime, sp, "process.run() options must be a map");
                const auto& entries = args[2].asMap()->entries;
                auto getOpt = [&](const std::string& k) -> const Value* {
                    auto it = entries.find(MapKey(k));
                    return (it == entries.end()) ? nullptr : &it->second;
                };
                if (const Value* tv = getOpt("timeout_ms")) {
                    timeoutMs = parseTimeoutMs(*tv, kMaxProcTimeoutMs, "process.run", sp);
                }
                if (const Value* mv = getOpt("max_bytes")) {
                    if (!mv->isInt() || mv->asInt() < 1 || static_cast<size_t>(mv->asInt()) > kMaxProcMaxBytes) {
                        throw DragonError(ErrorCategory::Runtime, sp, "process.run() max_bytes must be in 1..4194304");
                    }
                    maxBytes = static_cast<size_t>(mv->asInt());
                }
                if (const Value* cv = getOpt("cwd")) {
                    if (!cv->isString() || cv->asString().empty()) {
                        throw DragonError(ErrorCategory::Runtime, sp, "process.run() cwd must be non-empty string");
                    }
                    std::error_code ec;
                    fs::path canon = fs::weakly_canonical(fs::path(cv->asString()), ec);
                    if (ec || !interp.moduleLoader().isPathAllowed(canon.string())) {
                        throw DragonError(ErrorCategory::Runtime, sp, "process.run() cwd denied outside sandbox root");
                    }
                    cwdPath = canon.string();
                }
                if (const Value* ev = getOpt("env")) {
                    if (!ev->isMap()) throw DragonError(ErrorCategory::Runtime, sp, "process.run() env must be a map");
                    envPairs.clear();
                    for (const auto& kv : ev->asMap()->entries) {
                        if (!std::holds_alternative<std::string>(kv.first) || !kv.second.isString()) {
                            throw DragonError(ErrorCategory::Runtime, sp, "process.run() env must map string -> string");
                        }
                        envPairs.emplace_back(std::get<std::string>(kv.first), kv.second.asString());
                    }
                }
            }

#ifdef _WIN32
            auto toWide = [](const std::string& s) -> std::wstring {
                if (s.empty()) return {};
                int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
                std::wstring w(static_cast<size_t>(n), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
                return w;
            };
            auto quoteWinArg = [&](const std::string& a) -> std::wstring {
                std::string q = "\"";
                for (char c : a) {
                    if (c == '"') q += "\\\"";
                    else q.push_back(c);
                }
                q += "\"";
                return toWide(q);
            };
            std::wstring cmdLine = quoteWinArg(exe);
            for (const auto& a : procArgs) {
                cmdLine += L" " + quoteWinArg(a);
            }
            SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
            HANDLE outR = nullptr, outW = nullptr, errR = nullptr, errW = nullptr;
            if (!CreatePipe(&outR, &outW, &sa, 0) || !CreatePipe(&errR, &errW, &sa, 0)) {
                if (outR) CloseHandle(outR);
                if (outW) CloseHandle(outW);
                throw DragonError(ErrorCategory::Runtime, sp, "process.run() CreatePipe failed");
            }
            SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
            SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdOutput = outW;
            si.hStdError = errW;
            si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
            PROCESS_INFORMATION pi{};
            std::wstring wCwd = toWide(cwdPath);
            BOOL ok = CreateProcessW(nullptr, &cmdLine[0], nullptr, nullptr, TRUE, 0, nullptr,
                                     cwdPath.empty() ? nullptr : wCwd.c_str(), &si, &pi);
            CloseHandle(outW);
            CloseHandle(errW);
            if (!ok) {
                CloseHandle(outR);
                CloseHandle(errR);
                throw DragonError(ErrorCategory::Runtime, sp, "process.run() failed to spawn: " + exe);
            }
            DWORD waitRc = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(timeoutMs));
            bool timedOut = (waitRc == WAIT_TIMEOUT);
            if (timedOut) {
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 2000);
            }
            DWORD exitCode = 1;
            GetExitCodeProcess(pi.hProcess, &exitCode);
            auto readPipe = [&](HANDLE h) -> std::string {
                std::string res;
                char buf[4096];
                DWORD got = 0;
                while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) {
                    size_t take = std::min<size_t>(got, maxBytes - std::min(maxBytes, res.size()));
                    res.append(buf, take);
                    if (res.size() >= maxBytes) break;
                }
                return res;
            };
            std::string outStr = readPipe(outR);
            std::string errStr = readPipe(errR);
            CloseHandle(outR);
            CloseHandle(errR);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            int64_t status = timedOut ? -1 : static_cast<int64_t>(exitCode);
#else
            int outPipe[2] = {-1, -1};
            int errPipe[2] = {-1, -1};
            if (::pipe(outPipe) != 0 || ::pipe(errPipe) != 0) {
                if (outPipe[0] >= 0) { ::close(outPipe[0]); ::close(outPipe[1]); }
                throw DragonError(ErrorCategory::Runtime, sp, "process.run() pipe() failed");
            }

            std::vector<std::string> envStrings;
            envStrings.reserve(envPairs.size());
            for (const auto& kv : envPairs) envStrings.push_back(kv.first + "=" + kv.second);

            // Build argv/envp in the parent BEFORE fork() so the child performs zero heap allocations.
            std::vector<char*> argvPtrs;
            argvPtrs.reserve(procArgs.size() + 2);
            argvPtrs.push_back(const_cast<char*>(exe.c_str()));
            for (const auto& a : procArgs) argvPtrs.push_back(const_cast<char*>(a.c_str()));
            argvPtrs.push_back(nullptr);

            std::vector<char*> envPtrs;
            envPtrs.reserve(envStrings.size() + 1);
            for (const auto& es : envStrings) envPtrs.push_back(const_cast<char*>(es.c_str()));
            envPtrs.push_back(nullptr);

            pid_t pid = ::fork();
            if (pid < 0) {
                ::close(outPipe[0]); ::close(outPipe[1]);
                ::close(errPipe[0]); ::close(errPipe[1]);
                throw DragonError(ErrorCategory::Runtime, sp, "process.run() fork() failed");
            }
            if (pid == 0) {
                ::dup2(outPipe[1], STDOUT_FILENO);
                ::dup2(errPipe[1], STDERR_FILENO);
                ::close(outPipe[0]); ::close(outPipe[1]);
                ::close(errPipe[0]); ::close(errPipe[1]);
                int devNull = ::open("/dev/null", O_RDONLY);
                if (devNull >= 0) {
                    ::dup2(devNull, STDIN_FILENO);
                    ::close(devNull);
                }
                if (!cwdPath.empty()) {
                    if (::chdir(cwdPath.c_str()) != 0) _exit(126);
                }
                ::execve(exe.c_str(), argvPtrs.data(), envPtrs.data());
                _exit(127);
            }

            ::close(outPipe[1]);
            ::close(errPipe[1]);
            setSocketNonBlocking(outPipe[0], true);
            setSocketNonBlocking(errPipe[0], true);

            std::string outStr, errStr;
            bool outOpen = true, errOpen = true;
            bool timedOut = false;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

            while (outOpen || errOpen) {
                auto now = std::chrono::steady_clock::now();
                if (now >= deadline) {
                    timedOut = true;
                    ::kill(pid, SIGKILL);
                    break;
                }
                int remMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
                struct pollfd pfds[2];
                nfds_t nfds = 0;
                int outIdx = -1, errIdx = -1;
                if (outOpen) { outIdx = static_cast<int>(nfds); pfds[nfds++] = {outPipe[0], POLLIN, 0}; }
                if (errOpen) { errIdx = static_cast<int>(nfds); pfds[nfds++] = {errPipe[0], POLLIN, 0}; }
                int prc = ::poll(pfds, nfds, std::max(1, remMs));
                if (prc == 0) {
                    timedOut = true;
                    ::kill(pid, SIGKILL);
                    break;
                }
                if (prc < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                auto drain = [&](int fd, std::string& dst, bool& openFlag) {
                    char buf[4096];
                    while (true) {
                        ssize_t n = ::read(fd, buf, sizeof(buf));
                        if (n > 0) {
                            if (dst.size() < maxBytes) {
                                size_t take = std::min<size_t>(static_cast<size_t>(n), maxBytes - dst.size());
                                dst.append(buf, take);
                            }
                        } else if (n == 0) {
                            openFlag = false;
                            break;
                        } else {
                            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) openFlag = false;
                            break;
                        }
                    }
                };
                if (outIdx >= 0 && (pfds[outIdx].revents & (POLLIN | POLLHUP | POLLERR))) drain(outPipe[0], outStr, outOpen);
                if (errIdx >= 0 && (pfds[errIdx].revents & (POLLIN | POLLHUP | POLLERR))) drain(errPipe[0], errStr, errOpen);
            }

            ::close(outPipe[0]);
            ::close(errPipe[0]);

            int wstatus = 0;
            while (::waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {}
            int64_t status = -1;
            if (!timedOut) {
                if (WIFEXITED(wstatus)) status = static_cast<int64_t>(WEXITSTATUS(wstatus));
                else if (WIFSIGNALED(wstatus)) status = -static_cast<int64_t>(WTERMSIG(wstatus));
            }
#endif
            auto resMap = std::make_shared<MapData>();
            resMap->entries[MapKey(std::string("status"))] = Value(status);
            resMap->entries[MapKey(std::string("stdout"))] = Value(outStr);
            resMap->entries[MapKey(std::string("stderr"))] = Value(errStr);
            resMap->entries[MapKey(std::string("timed_out"))] = Value(timedOut);
            return Value(resMap);
        });
        return true;
    }

    return false;
}

} // namespace dragon
