#include "lsp_analysis.h"
#include "parser.h"
#include "semantic.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace dragon {
namespace lsp {

namespace fs = std::filesystem;

namespace {

bool isIdentChar(unsigned char c) {
    return std::isalnum(c) || c == '_';
}

bool isValidIdentifierName(const std::string& name) {
    if (name.empty()) return false;
    unsigned char c0 = static_cast<unsigned char>(name[0]);
    if (!(std::isalpha(c0) || c0 == '_')) return false;
    for (size_t i = 1; i < name.size(); ++i) {
        if (!isIdentChar(static_cast<unsigned char>(name[i]))) return false;
    }
    static const std::unordered_set<std::string> kKeywords = {
        "let", "const", "say", "if", "else", "while", "for", "in",
        "def", "fn", "return", "break", "continue", "true", "false", "null",
        "try", "catch", "finally", "throw", "struct", "this", "import", "export", "as"
    };
    return kKeywords.find(name) == kKeywords.end();
}

const std::vector<std::string>& dragonKeywords() {
    static const std::vector<std::string> kw = {
        "let", "const", "say", "if", "else", "while", "for", "in",
        "def", "fn", "return", "break", "continue", "true", "false", "null",
        "try", "catch", "finally", "throw", "struct", "this", "import", "export", "as"
    };
    return kw;
}

uint32_t decodeUtf8Codepoint(const std::string& s, size_t& i) {
    unsigned char b0 = static_cast<unsigned char>(s[i]);
    if (b0 < 0x80) {
        ++i;
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        if ((b1 & 0xC0) == 0x80) {
            i += 2;
            return ((b0 & 0x1F) << 6) | (b1 & 0x3F);
        }
    } else if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            i += 3;
            return ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
        }
    } else if ((b0 & 0xF8) == 0xF0 && i + 3 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        unsigned char b3 = static_cast<unsigned char>(s[i + 3]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
            i += 4;
            return ((b0 & 0x07) << 18) | ((b1 & 0x3F) << 12) |
                   ((b2 & 0x3F) << 6) | (b3 & 0x3F);
        }
    }
    ++i;
    return 0xFFFD;
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percentDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string percentEncodePath(const std::string& s) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

bool readBoundedFile(const fs::path& p, std::string& out, bool& truncated) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return false;
    auto sz = fs::file_size(p, ec);
    if (ec) return false;
    truncated = sz > DocumentAnalysis::kMaxDocBytes;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;
    size_t toRead = truncated ? DocumentAnalysis::kMaxDocBytes : static_cast<size_t>(sz);
    out.assign(toRead, '\0');
    if (toRead > 0) {
        ifs.read(&out[0], static_cast<std::streamsize>(toRead));
        out.resize(static_cast<size_t>(ifs.gcount()));
    }
    return true;
}

} // namespace

size_t utf8ColToUtf16(const std::string& lineText, size_t utf8ByteCol) {
    size_t limit = std::min(utf8ByteCol, lineText.size());
    size_t utf16 = 0;
    size_t i = 0;
    while (i < limit) {
        uint32_t cp = decodeUtf8Codepoint(lineText, i);
        if (i > limit) {
            utf16 += (cp >= 0x10000) ? 2 : 1;
            break;
        }
        utf16 += (cp >= 0x10000) ? 2 : 1;
    }
    return utf16;
}

size_t utf16ColToUtf8(const std::string& lineText, size_t utf16Col) {
    size_t i = 0;
    size_t u16 = 0;
    while (i < lineText.size() && u16 < utf16Col) {
        size_t prev = i;
        uint32_t cp = decodeUtf8Codepoint(lineText, i);
        size_t units = (cp >= 0x10000) ? 2 : 1;
        if (u16 + units > utf16Col) {
            return prev;
        }
        u16 += units;
    }
    return i;
}

std::string uriToPath(const std::string& uri) {
    if (uri.rfind("file://", 0) == 0) {
        std::string rest = percentDecode(uri.substr(7));
        if (rest.rfind("localhost/", 0) == 0) {
            rest = rest.substr(9);
        }
#ifdef _WIN32
        if (rest.size() >= 3 && rest[0] == '/' && std::isalpha(static_cast<unsigned char>(rest[1])) && rest[2] == ':') {
            rest = rest.substr(1);
        }
#endif
        return rest;
    }
    return uri;
}

std::string pathToUri(const std::string& path) {
    if (path.rfind("file://", 0) == 0) return path;
    std::error_code ec;
    fs::path abs = fs::weakly_canonical(fs::path(path), ec);
    std::string p = ec ? path : abs.generic_string();
    if (!p.empty() && p[0] != '/') {
        p = "/" + p;
    }
    return "file://" + percentEncodePath(p);
}

bool isPathContained(const std::string& candidatePath, const std::string& rootPath) {
    if (rootPath.empty()) return true;
    std::error_code ec;
    fs::path cand = fs::weakly_canonical(fs::path(candidatePath), ec);
    if (ec) return false;
    fs::path root = fs::weakly_canonical(fs::path(rootPath), ec);
    if (ec) return false;

    auto ci = cand.begin();
    auto ri = root.begin();
    for (; ri != root.end(); ++ri, ++ci) {
        if (ci == cand.end() || *ci != *ri) return false;
    }
    return true;
}

void LineIndex::build(const std::string& src) {
    text = src;
    lineStarts.clear();
    lineStarts.push_back(0);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
            lineStarts.push_back(i + 1);
        } else if (text[i] == '\n') {
            lineStarts.push_back(i + 1);
        }
    }
}

std::string LineIndex::lineSlice(size_t line0) const {
    if (line0 >= lineStarts.size()) return "";
    size_t start = lineStarts[line0];
    size_t end = (line0 + 1 < lineStarts.size()) ? lineStarts[line0 + 1] : text.size();
    while (end > start && (text[end - 1] == '\n' || text[end - 1] == '\r')) {
        --end;
    }
    return text.substr(start, end - start);
}

LspPosition LineIndex::offsetToPos(size_t offset, PositionEncoding enc) const {
    if (lineStarts.empty()) return {0, 0};
    size_t clamped = std::min(offset, text.size());
    auto it = std::upper_bound(lineStarts.begin(), lineStarts.end(), clamped);
    size_t line0 = (it == lineStarts.begin()) ? 0 : static_cast<size_t>(it - lineStarts.begin() - 1);
    size_t lineStart = lineStarts[line0];
    size_t byteCol = clamped >= lineStart ? clamped - lineStart : 0;
    std::string lt = lineSlice(line0);
    byteCol = std::min(byteCol, lt.size());
    size_t ch = (enc == PositionEncoding::Utf8) ? byteCol : utf8ColToUtf16(lt, byteCol);
    return {line0, ch};
}

size_t LineIndex::posToOffset(LspPosition pos, PositionEncoding enc) const {
    if (lineStarts.empty()) return 0;
    if (pos.line >= lineStarts.size()) return text.size();
    std::string lt = lineSlice(pos.line);
    size_t byteCol = (enc == PositionEncoding::Utf8)
                         ? std::min(pos.character, lt.size())
                         : utf16ColToUtf8(lt, pos.character);
    return std::min(lineStarts[pos.line] + byteCol, text.size());
}

std::string applyIncrementalEdit(const std::string& original,
                                 LspRange range,
                                 const std::string& newText,
                                 PositionEncoding enc) {
    LineIndex idx;
    idx.build(original);
    size_t start = idx.posToOffset(range.start, enc);
    size_t end = idx.posToOffset(range.end, enc);
    if (end < start) std::swap(start, end);
    std::string result;
    result.reserve(original.size() - (end - start) + newText.size());
    result.append(original, 0, start);
    result.append(newText);
    result.append(original, end, original.size() - end);
    return result;
}

int DocumentAnalysis::scopeAtOffset(size_t offset) const {
    int bestScope = 0;
    size_t bestSpan = SIZE_MAX;
    for (const auto& s : scopes) {
        if (offset >= s.startOffset && offset <= s.endOffset) {
            size_t len = s.endOffset - s.startOffset;
            if (len <= bestSpan) {
                bestSpan = len;
                bestScope = s.id;
            }
        }
    }
    return bestScope;
}

int DocumentAnalysis::lookupInScope(int scopeId, const std::string& name) const {
    int cur = scopeId;
    int guard = 0;
    while (cur >= 0 && static_cast<size_t>(cur) < scopes.size() && guard++ < 512) {
        const auto& sc = scopes[static_cast<size_t>(cur)];
        auto it = sc.bindings.find(name);
        if (it != sc.bindings.end()) return it->second;
        cur = sc.parentId;
    }
    return -1;
}

const SymbolDecl* DocumentAnalysis::findSymbolAtOffset(size_t offset,
                                                         int* outRefSymbolId,
                                                         bool* outDynamic) const {
    if (outRefSymbolId) *outRefSymbolId = -1;
    if (outDynamic) *outDynamic = false;

    for (const auto& sym : symbols) {
        if (offset >= sym.selStartOffset && offset <= sym.selEndOffset && sym.selEndOffset > sym.selStartOffset) {
            if (outRefSymbolId) *outRefSymbolId = sym.id;
            return &sym;
        }
    }
    for (const auto& ref : refs) {
        if (offset >= ref.startOffset && offset <= ref.endOffset && ref.endOffset > ref.startOffset) {
            if (outRefSymbolId) *outRefSymbolId = ref.symbolId;
            if (outDynamic) *outDynamic = ref.isDynamicMember;
            if (ref.symbolId >= 0 && static_cast<size_t>(ref.symbolId) < symbols.size()) {
                return &symbols[static_cast<size_t>(ref.symbolId)];
            }
            return nullptr;
        }
    }
    return nullptr;
}

namespace {

LspRange spanToRange(const SourceSpan& sp, const LineIndex& lines, PositionEncoding enc) {
    size_t s = std::min(sp.startOffset, lines.text.size());
    size_t e = std::min(sp.endOffset, lines.text.size());
    if (e <= s && s < lines.text.size()) {
        e = std::min(s + 1, lines.text.size());
    }
    if (s == 0 && e == 0 && sp.line >= 1) {
        size_t l0 = sp.line - 1;
        size_t c0 = (sp.column >= 1) ? (sp.column - 1) : 0;
        LspPosition startPos = lines.offsetToPos(
            (l0 < lines.lineCount() ? lines.lineStarts[l0] : lines.text.size()) + c0, enc);
        LspPosition endPos = startPos;
        endPos.character += 1;
        return {startPos, endPos};
    }
    return {lines.offsetToPos(s, enc), lines.offsetToPos(e, enc)};
}

std::string formatDiagMessage(const DragonError& err) {
    return err.what();
}

class AstIndexer {
public:
    AstIndexer(DocumentAnalysis& doc, PositionEncoding enc)
        : doc_(doc), enc_(enc) {
        ScopeNode root;
        root.id = 0;
        root.parentId = -1;
        root.startOffset = 0;
        root.endOffset = doc_.lines.text.size();
        doc_.scopes.push_back(std::move(root));
        builtinSet_.reserve(globalBuiltinMetadata().size());
        for (const auto& b : globalBuiltinMetadata()) {
            builtinSet_.insert(b.name);
        }
    }

    void run(const Program& prog) {
        for (const auto& stmt : prog.statements) {
            visitStmt(stmt.get(), 0, false, "");
        }
    }

private:
    DocumentAnalysis& doc_;
    PositionEncoding enc_;
    std::unordered_set<std::string> builtinSet_;

    int pushScope(int parentId, size_t startOff, size_t endOff) {
        ScopeNode sc;
        sc.id = static_cast<int>(doc_.scopes.size());
        sc.parentId = parentId;
        sc.startOffset = std::min(startOff, doc_.lines.text.size());
        sc.endOffset = std::max(sc.startOffset, std::min(endOff, doc_.lines.text.size()));
        doc_.scopes.push_back(std::move(sc));
        return static_cast<int>(doc_.scopes.size()) - 1;
    }

    size_t spanStart(const SourceSpan& sp) const {
        if (sp.startOffset > 0 || sp.line <= 1) {
            if (sp.startOffset == 0 && sp.column > 1 && !doc_.lines.text.empty()) {
                return std::min(sp.column - 1, doc_.lines.text.size());
            }
            return std::min(sp.startOffset, doc_.lines.text.size());
        }
        size_t l0 = sp.line - 1;
        size_t c0 = (sp.column >= 1) ? (sp.column - 1) : 0;
        size_t base = (l0 < doc_.lines.lineCount()) ? doc_.lines.lineStarts[l0] : doc_.lines.text.size();
        return std::min(base + c0, doc_.lines.text.size());
    }

    size_t spanEnd(const SourceSpan& sp, size_t fallbackLen = 0) const {
        size_t s = spanStart(sp);
        if (sp.endOffset > s) return std::min(sp.endOffset, doc_.lines.text.size());
        if (fallbackLen > 0) return std::min(s + fallbackLen, doc_.lines.text.size());
        return doc_.lines.text.size();
    }

    std::pair<size_t, size_t> findIdentSpan(const std::string& name, size_t minOff, size_t maxOff = SIZE_MAX) const {
        size_t hi = (maxOff > minOff && maxOff != SIZE_MAX) ? maxOff : doc_.lines.text.size();
        for (const auto& tok : doc_.tokens) {
            if (tok.type == TokenType::IDENTIFIER && tok.lexeme == name) {
                size_t ts = spanStart(tok.span);
                size_t te = std::min(ts + tok.lexeme.size(), doc_.lines.text.size());
                if (ts >= minOff && ts <= hi) {
                    return {ts, te};
                }
            }
        }
        return {minOff, std::min(doc_.lines.text.size(), minOff + name.size())};
    }

    int addSymbol(SymbolDecl sym, int scopeId, bool warnDuplicates) {
        if (doc_.symbols.size() >= DocumentAnalysis::kMaxSymbolsPerDoc) {
            doc_.truncated = true;
            return -1;
        }
        if (scopeId >= 0 && static_cast<size_t>(scopeId) < doc_.scopes.size()) {
            auto& bindings = doc_.scopes[static_cast<size_t>(scopeId)].bindings;
            if (warnDuplicates && bindings.find(sym.name) != bindings.end()) {
                LspDiagnostic d;
                d.range = {doc_.lines.offsetToPos(sym.selStartOffset, enc_),
                           doc_.lines.offsetToPos(sym.selEndOffset, enc_)};
                d.severity = 2;
                d.code = "duplicate-declaration";
                d.message = "Duplicate declaration of '" + sym.name + "' in the same scope";
                doc_.diagnostics.push_back(std::move(d));
            }
            sym.id = static_cast<int>(doc_.symbols.size());
            sym.scopeId = scopeId;
            bindings[sym.name] = sym.id;
            doc_.symbols.push_back(std::move(sym));
            return doc_.symbols.back().id;
        }
        return -1;
    }

    std::string inferExprStruct(const Expr* expr, int scopeId) const {
        if (!expr) return "";
        if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (auto* id = dynamic_cast<const IdentifierExpr*>(call->callee.get())) {
                int sid = doc_.lookupInScope(scopeId, id->name);
                if (sid >= 0 && doc_.symbols[static_cast<size_t>(sid)].kind == LspSymbolKind::Struct) {
                    return id->name;
                }
            }
        } else if (auto* id = dynamic_cast<const IdentifierExpr*>(expr)) {
            int sid = doc_.lookupInScope(scopeId, id->name);
            if (sid >= 0) return doc_.symbols[static_cast<size_t>(sid)].inferredStruct;
        }
        return "";
    }

    void visitStmt(const Stmt* stmt, int scopeId, bool exported, const std::string& containerName) {
        if (!stmt) return;

        if (auto* exp = dynamic_cast<const ExportStmt*>(stmt)) {
            if (exp->decl) {
                visitStmt(exp->decl.get(), scopeId, true, containerName);
            } else if (!exp->symbolName.empty()) {
                int sid = doc_.lookupInScope(scopeId, exp->symbolName);
                if (sid >= 0) {
                    doc_.symbols[static_cast<size_t>(sid)].isExported = true;
                    doc_.exportedSymbols[exp->symbolName] = sid;
                    auto sp = findIdentSpan(exp->symbolName, exp->span.startOffset, exp->span.endOffset);
                    doc_.refs.push_back({sid, exp->symbolName, scopeId, sp.first, sp.second, false, false});
                }
            }
            return;
        }

        if (auto* letS = dynamic_cast<const LetStmt*>(stmt)) {
            visitExpr(letS->initializer.get(), scopeId, false);
            SymbolDecl sym;
            sym.name = letS->name;
            sym.kind = letS->isConst ? LspSymbolKind::Constant : LspSymbolKind::Variable;
            sym.isConst = letS->isConst;
            sym.isExported = exported;
            sym.containerName = containerName;
            sym.inferredStruct = inferExprStruct(letS->initializer.get(), scopeId);
            sym.startOffset = spanStart(letS->span);
            auto sel = findIdentSpan(letS->name, sym.startOffset);
            sym.selStartOffset = sel.first;
            sym.selEndOffset = sel.second;
            sym.endOffset = letS->initializer ? std::max(sel.second, spanEnd(letS->initializer->span)) : sel.second;
            int id = addSymbol(std::move(sym), scopeId, true);
            if (exported && id >= 0) doc_.exportedSymbols[letS->name] = id;
            return;
        }

        if (auto* defS = dynamic_cast<const DefStmt*>(stmt)) {
            SymbolDecl sym;
            sym.name = defS->name;
            sym.kind = containerName.empty() ? LspSymbolKind::Function : LspSymbolKind::Method;
            sym.isExported = exported;
            sym.containerName = containerName;
            sym.startOffset = spanStart(defS->span);
            auto sel = findIdentSpan(defS->name, sym.startOffset);
            sym.selStartOffset = sel.first;
            sym.selEndOffset = sel.second;
            sym.endOffset = defS->body ? std::max(sel.second, spanEnd(defS->body->span)) : sel.second;

            size_t minA = 0;
            size_t maxA = defS->params.size();
            for (const auto& p : defS->params) {
                sym.params.push_back((p.isVariadic ? "..." : "") + p.name);
                if (p.isVariadic) sym.isVariadic = true;
                else if (!p.defaultValue) ++minA;
            }
            sym.minArity = minA;
            sym.maxArity = sym.isVariadic ? SIZE_MAX : maxA;

            int fnId = addSymbol(std::move(sym), scopeId, true);
            if (exported && fnId >= 0) doc_.exportedSymbols[defS->name] = fnId;

            if (defS->body) {
                size_t bodyStart = spanStart(defS->body->span);
                size_t bodyEnd = spanEnd(defS->body->span);
                int fnScope = pushScope(scopeId, sym.startOffset, std::max(sym.endOffset, bodyEnd));
                for (const auto& p : defS->params) {
                    SymbolDecl ps;
                    ps.name = p.name;
                    ps.kind = LspSymbolKind::Variable;
                    ps.containerName = defS->name;
                    ps.startOffset = sym.startOffset;
                    ps.endOffset = bodyStart;
                    auto psel = findIdentSpan(p.name, sym.startOffset, bodyStart);
                    ps.selStartOffset = psel.first;
                    ps.selEndOffset = psel.second;
                    addSymbol(std::move(ps), fnScope, false);
                    if (p.defaultValue) visitExpr(p.defaultValue.get(), fnScope, false);
                }
                visitBlock(defS->body.get(), fnScope, false);
            }
            return;
        }

        if (auto* st = dynamic_cast<const StructStmt*>(stmt)) {
            SymbolDecl sym;
            sym.name = st->name;
            sym.kind = LspSymbolKind::Struct;
            sym.isExported = exported;
            sym.startOffset = spanStart(st->span);
            auto sel = findIdentSpan(st->name, sym.startOffset);
            sym.selStartOffset = sel.first;
            sym.selEndOffset = sel.second;
            sym.endOffset = sel.second;
            for (const auto& m : st->methods) {
                if (m && m->body) {
                    sym.endOffset = std::max(sym.endOffset, spanEnd(m->body->span));
                }
            }
            int stId = addSymbol(std::move(sym), scopeId, true);
            if (stId >= 0) {
                doc_.structSymbols[st->name] = stId;
                if (exported) doc_.exportedSymbols[st->name] = stId;
            }
            int stScope = pushScope(scopeId, st->span.startOffset, st->span.endOffset);
            for (const auto& f : st->fields) {
                SymbolDecl fsym;
                fsym.name = f;
                fsym.kind = LspSymbolKind::Field;
                fsym.containerName = st->name;
                fsym.startOffset = st->span.startOffset;
                fsym.endOffset = st->span.endOffset;
                auto fsel = findIdentSpan(f, sel.second, st->span.endOffset);
                fsym.selStartOffset = fsel.first;
                fsym.selEndOffset = fsel.second;
                addSymbol(std::move(fsym), stScope, true);
            }
            for (const auto& m : st->methods) {
                visitStmt(m.get(), stScope, false, st->name);
            }
            return;
        }

        if (auto* imp = dynamic_cast<const ImportStmt*>(stmt)) {
            ImportInfo info;
            info.path = imp->path;
            info.alias = imp->alias;
            info.isStdModule = imp->path.rfind("std/", 0) == 0;
            info.startOffset = imp->span.startOffset;
            info.endOffset = imp->span.endOffset;
            doc_.imports.push_back(info);

            if (info.isStdModule && !findStdlibModuleMetadata(imp->path)) {
                LspDiagnostic d;
                d.range = spanToRange(imp->span, doc_.lines, enc_);
                d.severity = 1;
                d.code = "unknown-stdlib-module";
                d.message = "Unknown standard-library module '" + imp->path + "'";
                doc_.diagnostics.push_back(std::move(d));
            }

            if (!imp->alias.empty()) {
                SymbolDecl sym;
                sym.name = imp->alias;
                sym.kind = LspSymbolKind::Module;
                sym.importPath = imp->path;
                if (info.isStdModule) sym.inferredStdModule = imp->path;
                sym.startOffset = spanStart(imp->span);
                auto sel = findIdentSpan(imp->alias, sym.startOffset);
                sym.selStartOffset = sel.first;
                sym.selEndOffset = sel.second;
                sym.endOffset = sel.second;
                addSymbol(std::move(sym), scopeId, true);
            }
            return;
        }

        if (auto* blk = dynamic_cast<const BlockStmt*>(stmt)) {
            visitBlock(blk, scopeId, true);
            return;
        }
        if (auto* sayS = dynamic_cast<const SayStmt*>(stmt)) {
            visitExpr(sayS->expr.get(), scopeId, false);
            return;
        }
        if (auto* exS = dynamic_cast<const ExprStmt*>(stmt)) {
            visitExpr(exS->expr.get(), scopeId, false);
            return;
        }
        if (auto* ifS = dynamic_cast<const IfStmt*>(stmt)) {
            visitExpr(ifS->condition.get(), scopeId, false);
            visitBlock(ifS->thenBranch.get(), scopeId, true);
            visitStmt(ifS->elseBranch.get(), scopeId, false, containerName);
            return;
        }
        if (auto* whS = dynamic_cast<const WhileStmt*>(stmt)) {
            visitExpr(whS->condition.get(), scopeId, false);
            visitBlock(whS->body.get(), scopeId, true);
            return;
        }
        if (auto* forS = dynamic_cast<const ForStmt*>(stmt)) {
            visitExpr(forS->iterable.get(), scopeId, false);
            int forScope = pushScope(scopeId, forS->span.startOffset, forS->span.endOffset);
            SymbolDecl vs;
            vs.name = forS->varName;
            vs.kind = LspSymbolKind::Variable;
            vs.startOffset = forS->span.startOffset;
            vs.endOffset = forS->span.endOffset;
            auto vsel = findIdentSpan(forS->varName, forS->span.startOffset, forS->span.endOffset);
            vs.selStartOffset = vsel.first;
            vs.selEndOffset = vsel.second;
            addSymbol(std::move(vs), forScope, false);
            visitBlock(forS->body.get(), forScope, false);
            return;
        }
        if (auto* retS = dynamic_cast<const ReturnStmt*>(stmt)) {
            visitExpr(retS->value.get(), scopeId, false);
            return;
        }
        if (auto* thrS = dynamic_cast<const ThrowStmt*>(stmt)) {
            visitExpr(thrS->value.get(), scopeId, false);
            return;
        }
        if (auto* tryS = dynamic_cast<const TryStmt*>(stmt)) {
            visitBlock(tryS->tryBlock.get(), scopeId, true);
            if (tryS->catchBlock) {
                int cScope = pushScope(scopeId, tryS->catchBlock->span.startOffset, tryS->catchBlock->span.endOffset);
                if (!tryS->catchVar.empty()) {
                    SymbolDecl cs;
                    cs.name = tryS->catchVar;
                    cs.kind = LspSymbolKind::Variable;
                    cs.startOffset = tryS->catchBlock->span.startOffset;
                    cs.endOffset = tryS->catchBlock->span.endOffset;
                    auto csel = findIdentSpan(tryS->catchVar, tryS->tryBlock ? tryS->tryBlock->span.endOffset : tryS->span.startOffset,
                                              tryS->catchBlock->span.startOffset);
                    cs.selStartOffset = csel.first;
                    cs.selEndOffset = csel.second;
                    addSymbol(std::move(cs), cScope, false);
                }
                visitBlock(tryS->catchBlock.get(), cScope, false);
            }
            visitBlock(tryS->finallyBlock.get(), scopeId, true);
            return;
        }
    }

    void visitBlock(const BlockStmt* blk, int parentScope, bool createNewScope) {
        if (!blk) return;
        int sc = createNewScope ? pushScope(parentScope, blk->span.startOffset, blk->span.endOffset) : parentScope;
        for (const auto& s : blk->statements) {
            visitStmt(s.get(), sc, false, "");
        }
    }

    void visitExpr(const Expr* expr, int scopeId, bool isWriteTarget) {
        if (!expr) return;
        if (auto* id = dynamic_cast<const IdentifierExpr*>(expr)) {
            int sid = doc_.lookupInScope(scopeId, id->name);
            size_t idStart = spanStart(id->span);
            size_t idEnd = std::min(idStart + id->name.size(), doc_.lines.text.size());
            if (sid >= 0) {
                doc_.refs.push_back({sid, id->name, scopeId, idStart, idEnd, isWriteTarget, false});
            } else if (builtinSet_.find(id->name) == builtinSet_.end()) {
                LspDiagnostic d;
                d.range = spanToRange(id->span, doc_.lines, enc_);
                d.severity = 2;
                d.code = "unresolved-symbol";
                d.message = "Symbol '" + id->name + "' is not declared in lexical scope";
                doc_.diagnostics.push_back(std::move(d));
            }
            return;
        }
        if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            visitExpr(un->operand.get(), scopeId, false);
            return;
        }
        if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            visitExpr(bin->left.get(), scopeId, false);
            visitExpr(bin->right.get(), scopeId, false);
            return;
        }
        if (auto* log = dynamic_cast<const LogicalExpr*>(expr)) {
            visitExpr(log->left.get(), scopeId, false);
            visitExpr(log->right.get(), scopeId, false);
            return;
        }
        if (auto* grp = dynamic_cast<const GroupingExpr*>(expr)) {
            visitExpr(grp->inner.get(), scopeId, false);
            return;
        }
        if (auto* asg = dynamic_cast<const AssignExpr*>(expr)) {
            visitExpr(asg->target.get(), scopeId, true);
            visitExpr(asg->value.get(), scopeId, false);
            return;
        }
        if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
            visitExpr(call->callee.get(), scopeId, false);
            for (const auto& a : call->args) {
                visitExpr(a.get(), scopeId, false);
            }
            checkCallArity(call, scopeId);
            return;
        }
        if (auto* list = dynamic_cast<const ListExpr*>(expr)) {
            for (const auto& e : list->elements) visitExpr(e.get(), scopeId, false);
            return;
        }
        if (auto* mp = dynamic_cast<const MapExpr*>(expr)) {
            for (const auto& kv : mp->entries) {
                visitExpr(kv.first.get(), scopeId, false);
                visitExpr(kv.second.get(), scopeId, false);
            }
            return;
        }
        if (auto* idx = dynamic_cast<const IndexExpr*>(expr)) {
            visitExpr(idx->object.get(), scopeId, false);
            visitExpr(idx->index.get(), scopeId, false);
            return;
        }
        if (auto* sl = dynamic_cast<const SliceExpr*>(expr)) {
            visitExpr(sl->object.get(), scopeId, false);
            visitExpr(sl->start.get(), scopeId, false);
            visitExpr(sl->end.get(), scopeId, false);
            return;
        }
        if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            visitExpr(mem->object.get(), scopeId, false);
            int targetSid = -1;
            if (auto* objId = dynamic_cast<const IdentifierExpr*>(mem->object.get())) {
                int objSym = doc_.lookupInScope(scopeId, objId->name);
                if (objSym >= 0) {
                    const auto& sym = doc_.symbols[static_cast<size_t>(objSym)];
                    if (!sym.inferredStruct.empty()) {
                        auto stIt = doc_.structSymbols.find(sym.inferredStruct);
                        if (stIt != doc_.structSymbols.end()) {
                            for (const auto& s : doc_.symbols) {
                                if (s.containerName == sym.inferredStruct && s.name == mem->member) {
                                    targetSid = s.id;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            auto mspan = findIdentSpan(mem->member, mem->span.startOffset, mem->span.endOffset);
            doc_.refs.push_back({targetSid, mem->member, scopeId, mspan.first, mspan.second, isWriteTarget, targetSid < 0});
            return;
        }
        if (auto* fn = dynamic_cast<const FnExpr*>(expr)) {
            int fnScope = pushScope(scopeId, fn->span.startOffset, fn->span.endOffset);
            for (const auto& p : fn->params) {
                SymbolDecl ps;
                ps.name = p.name;
                ps.kind = LspSymbolKind::Variable;
                ps.startOffset = fn->span.startOffset;
                ps.endOffset = fn->body ? fn->body->span.startOffset : fn->span.endOffset;
                auto psel = findIdentSpan(p.name, ps.startOffset, ps.endOffset);
                ps.selStartOffset = psel.first;
                ps.selEndOffset = psel.second;
                addSymbol(std::move(ps), fnScope, false);
                if (p.defaultValue) visitExpr(p.defaultValue.get(), fnScope, false);
            }
            visitBlock(fn->body.get(), fnScope, false);
            return;
        }
        if (auto* interp = dynamic_cast<const InterpStringExpr*>(expr)) {
            for (const auto& ex : interp->exprs) visitExpr(ex.get(), scopeId, false);
            return;
        }
    }

    void checkCallArity(const CallExpr* call, int scopeId) {
        size_t argc = call->args.size();
        if (auto* id = dynamic_cast<const IdentifierExpr*>(call->callee.get())) {
            int sid = doc_.lookupInScope(scopeId, id->name);
            if (sid >= 0) {
                const auto& sym = doc_.symbols[static_cast<size_t>(sid)];
                if (sym.kind == LspSymbolKind::Function && !sym.isVariadic) {
                    if (argc < sym.minArity || argc > sym.maxArity) {
                        LspDiagnostic d;
                        d.range = spanToRange(call->span, doc_.lines, enc_);
                        d.severity = 1;
                        d.code = "arity-mismatch";
                        d.message = "Function '" + sym.name + "' expects " +
                                    std::to_string(sym.minArity) +
                                    (sym.minArity == sym.maxArity ? "" : ".." + std::to_string(sym.maxArity)) +
                                    " argument(s), got " + std::to_string(argc);
                        doc_.diagnostics.push_back(std::move(d));
                    }
                }
            } else {
                for (const auto& b : globalBuiltinMetadata()) {
                    if (b.name == id->name && b.maxArity != SIZE_MAX) {
                        if (argc < b.minArity || argc > b.maxArity) {
                            LspDiagnostic d;
                            d.range = spanToRange(call->span, doc_.lines, enc_);
                            d.severity = 1;
                            d.code = "arity-mismatch";
                            d.message = "Builtin '" + b.name + "' expects " +
                                        std::to_string(b.minArity) +
                                        (b.minArity == b.maxArity ? "" : ".." + std::to_string(b.maxArity)) +
                                        " argument(s), got " + std::to_string(argc);
                            doc_.diagnostics.push_back(std::move(d));
                        }
                        break;
                    }
                }
            }
        } else if (auto* mem = dynamic_cast<const MemberExpr*>(call->callee.get())) {
            if (auto* modId = dynamic_cast<const IdentifierExpr*>(mem->object.get())) {
                int sid = doc_.lookupInScope(scopeId, modId->name);
                if (sid >= 0 && !doc_.symbols[static_cast<size_t>(sid)].inferredStdModule.empty()) {
                    const std::string& modName = doc_.symbols[static_cast<size_t>(sid)].inferredStdModule;
                    if (const auto* fn = findStdlibFunctionMetadata(modName, mem->member)) {
                        if (!fn->isConstant && fn->maxArity != SIZE_MAX) {
                            if (argc < fn->minArity || argc > fn->maxArity) {
                                LspDiagnostic d;
                                d.range = spanToRange(call->span, doc_.lines, enc_);
                                d.severity = 1;
                                d.code = "arity-mismatch";
                                d.message = "'" + modName + "." + fn->name + "' expects " +
                                            std::to_string(fn->minArity) +
                                            (fn->minArity == fn->maxArity ? "" : ".." + std::to_string(fn->maxArity)) +
                                            " argument(s), got " + std::to_string(argc);
                                doc_.diagnostics.push_back(std::move(d));
                            }
                        }
                    }
                }
            }
        }
    }
};

void extractTokenFallbackSymbolsAndCalls(DocumentAnalysis& doc) {
    if (doc.scopes.empty()) {
        doc.scopes.push_back({0, -1, 0, doc.lines.text.size(), {}});
    }
    const auto& toks = doc.tokens;
    for (size_t i = 0; i < toks.size(); ++i) {
        if (!doc.parseSucceeded) {
            if ((toks[i].type == TokenType::KW_LET || toks[i].type == TokenType::KW_CONST ||
                 toks[i].type == TokenType::KW_DEF || toks[i].type == TokenType::KW_STRUCT) &&
                i + 1 < toks.size() && toks[i + 1].type == TokenType::IDENTIFIER &&
                doc.symbols.size() < DocumentAnalysis::kMaxSymbolsPerDoc) {
                SymbolDecl sym;
                sym.id = static_cast<int>(doc.symbols.size());
                sym.name = toks[i + 1].lexeme;
                sym.isConst = (toks[i].type == TokenType::KW_CONST);
                sym.kind = (toks[i].type == TokenType::KW_DEF) ? LspSymbolKind::Function
                         : (toks[i].type == TokenType::KW_STRUCT) ? LspSymbolKind::Struct
                         : (sym.isConst ? LspSymbolKind::Constant : LspSymbolKind::Variable);
                sym.startOffset = toks[i].span.startOffset;
                sym.endOffset = toks[i + 1].span.endOffset;
                sym.selStartOffset = toks[i + 1].span.startOffset;
                sym.selEndOffset = toks[i + 1].span.endOffset;
                doc.scopes[0].bindings[sym.name] = sym.id;
                doc.symbols.push_back(std::move(sym));
            } else if (toks[i].type == TokenType::KW_IMPORT && i + 1 < toks.size() &&
                       toks[i + 1].type == TokenType::STRING_LITERAL) {
                std::string impPath = toks[i + 1].lexeme;
                std::string alias;
                if (i + 3 < toks.size() && toks[i + 2].type == TokenType::KW_AS &&
                    toks[i + 3].type == TokenType::IDENTIFIER) {
                    alias = toks[i + 3].lexeme;
                }
                ImportInfo info;
                info.path = impPath;
                info.alias = alias;
                info.isStdModule = impPath.rfind("std/", 0) == 0;
                info.startOffset = toks[i].span.startOffset;
                info.endOffset = toks[i + 1].span.endOffset;
                doc.imports.push_back(info);
                if (!alias.empty() && doc.symbols.size() < DocumentAnalysis::kMaxSymbolsPerDoc) {
                    SymbolDecl sym;
                    sym.id = static_cast<int>(doc.symbols.size());
                    sym.name = alias;
                    sym.kind = LspSymbolKind::Module;
                    sym.importPath = impPath;
                    if (info.isStdModule) sym.inferredStdModule = impPath;
                    sym.startOffset = toks[i].span.startOffset;
                    sym.endOffset = toks[i + 3].span.endOffset;
                    sym.selStartOffset = toks[i + 3].span.startOffset;
                    sym.selEndOffset = toks[i + 3].span.endOffset;
                    doc.scopes[0].bindings[sym.name] = sym.id;
                    doc.symbols.push_back(std::move(sym));
                }
            }
        }

        if (toks[i].type == TokenType::LPAREN && i > 0) {
            CallSiteInfo cs;
            if (toks[i - 1].type == TokenType::IDENTIFIER) {
                if (i >= 3 && toks[i - 2].type == TokenType::DOT && toks[i - 3].type == TokenType::IDENTIFIER) {
                    cs.moduleAlias = toks[i - 3].lexeme;
                    cs.memberName = toks[i - 1].lexeme;
                } else {
                    cs.calleeName = toks[i - 1].lexeme;
                }
                cs.openParenOffset = toks[i].span.startOffset;
                cs.closeParenOffset = doc.lines.text.size();
                cs.scopeId = doc.scopeAtOffset(cs.openParenOffset);
                int depth = 1;
                for (size_t j = i + 1; j < toks.size(); ++j) {
                    if (toks[j].type == TokenType::LPAREN || toks[j].type == TokenType::LBRACE ||
                        toks[j].type == TokenType::LBRACKET) {
                        ++depth;
                    } else if (toks[j].type == TokenType::RPAREN || toks[j].type == TokenType::RBRACE ||
                               toks[j].type == TokenType::RBRACKET) {
                        --depth;
                        if (depth == 0 && toks[j].type == TokenType::RPAREN) {
                            cs.closeParenOffset = toks[j].span.endOffset;
                            break;
                        }
                    } else if (depth == 1 && toks[j].type == TokenType::COMMA) {
                        cs.commaOffsets.push_back(toks[j].span.startOffset);
                    }
                }
                doc.callSites.push_back(std::move(cs));
            }
        }
    }
}

} // namespace

std::shared_ptr<DocumentAnalysis> analyzeDocument(const std::string& uri,
                                                  const std::string& text,
                                                  int64_t version,
                                                  PositionEncoding enc) {
    auto doc = std::make_shared<DocumentAnalysis>();
    doc->uri = uri;
    doc->path = uriToPath(uri);
    doc->version = version;

    std::string bounded = text;
    if (bounded.size() > DocumentAnalysis::kMaxDocBytes) {
        bounded.resize(DocumentAnalysis::kMaxDocBytes);
        doc->truncated = true;
    }
    doc->lines.build(bounded);

    try {
        Lexer lexer(bounded, doc->path.empty() ? "<lsp>" : doc->path);
        doc->tokens = lexer.tokenize();
    } catch (const DragonError& err) {
        LspDiagnostic d;
        d.range = spanToRange(err.span(), doc->lines, enc);
        d.severity = 1;
        d.code = "lexical-error";
        d.message = formatDiagMessage(err);
        doc->diagnostics.push_back(std::move(d));
        extractTokenFallbackSymbolsAndCalls(*doc);
        return doc;
    } catch (const std::exception& ex) {
        LspDiagnostic d;
        d.range = {{0, 0}, {0, 1}};
        d.severity = 1;
        d.code = "lexical-error";
        d.message = ex.what();
        doc->diagnostics.push_back(std::move(d));
        extractTokenFallbackSymbolsAndCalls(*doc);
        return doc;
    }

    try {
        Parser parser(doc->tokens);
        Program prog = parser.parse();
        doc->parseSucceeded = true;

        try {
            SemanticAnalyzer sem;
            sem.analyze(prog);
        } catch (const SemanticErrorCollection& secs) {
            for (const auto& e : secs.errors()) {
                LspDiagnostic d;
                d.range = spanToRange(e.span(), doc->lines, enc);
                d.severity = 1;
                d.code = "semantic-error";
                d.message = formatDiagMessage(e);
                doc->diagnostics.push_back(std::move(d));
            }
        } catch (const DragonError& e) {
            LspDiagnostic d;
            d.range = spanToRange(e.span(), doc->lines, enc);
            d.severity = 1;
            d.code = "semantic-error";
            d.message = formatDiagMessage(e);
            doc->diagnostics.push_back(std::move(d));
        }

        AstIndexer indexer(*doc, enc);
        indexer.run(prog);
    } catch (const ParseErrorCollection& pec) {
        for (const auto& e : pec.errors()) {
            LspDiagnostic d;
            d.range = spanToRange(e.span(), doc->lines, enc);
            d.severity = 1;
            d.code = "syntax-error";
            d.message = formatDiagMessage(e);
            doc->diagnostics.push_back(std::move(d));
        }
    } catch (const DragonError& e) {
        LspDiagnostic d;
        d.range = spanToRange(e.span(), doc->lines, enc);
        d.severity = 1;
        d.code = "syntax-error";
        d.message = formatDiagMessage(e);
        doc->diagnostics.push_back(std::move(d));
    }

    extractTokenFallbackSymbolsAndCalls(*doc);
    return doc;
}

void WorkspaceIndex::setRootUri(const std::string& rootUri, PositionEncoding enc) {
    if (rootUri.empty()) {
        rootPath_.clear();
        return;
    }
    std::string p = uriToPath(rootUri);
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(fs::path(p), ec);
    rootPath_ = ec ? p : canon.string();
    indexWorkspace(enc);
}

void WorkspaceIndex::indexWorkspace(PositionEncoding enc) {
    diskDocs_.clear();
    if (rootPath_.empty()) return;
    std::error_code ec;
    if (!fs::exists(rootPath_, ec) || !fs::is_directory(rootPath_, ec)) return;

    fs::recursive_directory_iterator it(
        rootPath_, fs::directory_options::skip_permission_denied, ec);
    fs::recursive_directory_iterator end;

    for (; it != end && diskDocs_.size() < kMaxIndexedDocs; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (static_cast<size_t>(it.depth()) > kMaxWorkspaceDepth) {
            it.disable_recursion_pending();
            continue;
        }
        const auto& entry = *it;
        if (entry.is_symlink(ec)) {
            it.disable_recursion_pending();
            continue;
        }
        std::string fname = entry.path().filename().string();
        if (entry.is_directory(ec)) {
            if (fname == ".git" || fname == "build" || fname == "build-asan" ||
                fname == "build-tsan" || fname == "node_modules" || fname == ".dragon") {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".drn") continue;
        std::string pathStr = entry.path().string();
        if (!isPathContained(pathStr, rootPath_)) continue;
        std::string uri = pathToUri(pathStr);
        if (openDocs_.find(uri) != openDocs_.end()) continue;

        std::string content;
        bool trunc = false;
        if (readBoundedFile(entry.path(), content, trunc)) {
            auto doc = analyzeDocument(uri, content, 0, enc);
            doc->truncated = doc->truncated || trunc;
            diskDocs_[uri] = std::move(doc);
        }
    }
}

std::shared_ptr<DocumentAnalysis> WorkspaceIndex::openDocument(const std::string& uri,
                                                               const std::string& text,
                                                               int64_t version,
                                                               PositionEncoding enc) {
    auto doc = analyzeDocument(uri, text, version, enc);
    openDocs_[uri] = doc;
    return doc;
}

std::shared_ptr<DocumentAnalysis> WorkspaceIndex::updateDocument(const std::string& uri,
                                                                 const std::string& text,
                                                                 int64_t version,
                                                                 PositionEncoding enc) {
    auto it = openDocs_.find(uri);
    if (it != openDocs_.end() && version > 0 && it->second->version > version) {
        return it->second;
    }
    auto doc = analyzeDocument(uri, text, version, enc);
    openDocs_[uri] = doc;
    return doc;
}

void WorkspaceIndex::closeDocument(const std::string& uri, PositionEncoding enc) {
    openDocs_.erase(uri);
    std::string p = uriToPath(uri);
    if (!p.empty() && isPathContained(p, rootPath_) && diskDocs_.size() < kMaxIndexedDocs) {
        std::string content;
        bool trunc = false;
        if (readBoundedFile(fs::path(p), content, trunc)) {
            diskDocs_[uri] = analyzeDocument(uri, content, 0, enc);
            return;
        }
    }
    diskDocs_.erase(uri);
}

std::shared_ptr<DocumentAnalysis> WorkspaceIndex::getDocument(const std::string& uri) const {
    auto it = openDocs_.find(uri);
    if (it != openDocs_.end()) return it->second;
    auto dit = diskDocs_.find(uri);
    if (dit != diskDocs_.end()) return dit->second;
    return nullptr;
}

void WorkspaceIndex::handleWatchedFileChange(const std::string& uri, int changeType, PositionEncoding enc) {
    if (openDocs_.find(uri) != openDocs_.end()) return; // unsaved buffer takes precedence
    if (changeType == 3) { // Deleted
        diskDocs_.erase(uri);
        return;
    }
    std::string p = uriToPath(uri);
    if (!p.empty() && isPathContained(p, rootPath_) && diskDocs_.size() < kMaxIndexedDocs) {
        std::string content;
        bool trunc = false;
        if (readBoundedFile(fs::path(p), content, trunc)) {
            diskDocs_[uri] = analyzeDocument(uri, content, 0, enc);
        }
    }
}

std::string WorkspaceIndex::resolveImportUri(const std::string& importerPath, const std::string& importPath) const {
    if (importPath.empty() || importPath.rfind("std/", 0) == 0) return "";
    std::error_code ec;
    fs::path baseDir = importerPath.empty() ? fs::path(rootPath_) : fs::path(importerPath).parent_path();
    if (baseDir.empty()) return "";
    fs::path candidate = baseDir / importPath;
    if (!fs::exists(candidate, ec) && candidate.extension().empty()) {
        fs::path withExt = candidate;
        withExt += ".drn";
        if (fs::exists(withExt, ec)) candidate = withExt;
    }
    std::string candStr = candidate.string();
    std::string bound = rootPath_.empty() ? baseDir.string() : rootPath_;
    if (!isPathContained(candStr, bound)) return "";
    return pathToUri(candStr);
}

std::shared_ptr<DocumentAnalysis> WorkspaceIndex::resolveImportedDoc(const std::string& importerPath,
                                                                       const std::string& importPath,
                                                                       PositionEncoding enc) const {
    std::string targetUri = resolveImportUri(importerPath, importPath);
    if (targetUri.empty()) return nullptr;
    if (auto d = getDocument(targetUri)) return d;
    std::string p = uriToPath(targetUri);
    std::string content;
    bool trunc = false;
    if (readBoundedFile(fs::path(p), content, trunc)) {
        return analyzeDocument(targetUri, content, 0, enc);
    }
    return nullptr;
}

std::vector<CompletionCandidate> WorkspaceIndex::complete(const std::string& uri,
                                                          LspPosition pos,
                                                          PositionEncoding enc,
                                                          bool snippetSupport) const {
    std::vector<CompletionCandidate> out;
    auto doc = getDocument(uri);
    if (!doc) return out;

    size_t offset = doc->lines.posToOffset(pos, enc);
    const std::string& text = doc->lines.text;

    // Check if cursor is inside `import "std/..."`
    {
        size_t lineStart = (pos.line < doc->lines.lineCount()) ? doc->lines.lineStarts[pos.line] : 0;
        std::string before = text.substr(lineStart, offset >= lineStart ? offset - lineStart : 0);
        auto impPos = before.find("import");
        auto quotePos = before.rfind('"');
        if (impPos != std::string::npos && quotePos != std::string::npos && quotePos > impPos) {
            std::string prefix = before.substr(quotePos + 1);
            for (const auto& mod : allStdlibModuleMetadata()) {
                if (prefix.empty() || mod.name.rfind(prefix, 0) == 0) {
                    CompletionCandidate c;
                    c.label = mod.name;
                    c.kind = LspCompletionKind::Module;
                    c.detail = "stdlib (" + mod.maturity + ")";
                    c.documentation = mod.summary + "\n\nPermissions: " + mod.permission;
                    c.insertText = mod.name;
                    out.push_back(std::move(c));
                }
            }
            return out;
        }
    }

    // Check if cursor follows `alias.`
    {
        size_t cur = offset;
        while (cur > 0 && isIdentChar(static_cast<unsigned char>(text[cur - 1]))) {
            --cur;
        }
        if (cur > 0 && text[cur - 1] == '.') {
            size_t objEnd = cur - 1;
            size_t objStart = objEnd;
            while (objStart > 0 && isIdentChar(static_cast<unsigned char>(text[objStart - 1]))) {
                --objStart;
            }
            std::string objName = text.substr(objStart, objEnd - objStart);
            if (!objName.empty()) {
                int scopeId = doc->scopeAtOffset(offset);
                int sid = doc->lookupInScope(scopeId, objName);
                if (sid >= 0) {
                    const auto& sym = doc->symbols[static_cast<size_t>(sid)];
                    if (!sym.inferredStdModule.empty()) {
                        if (const auto* mod = findStdlibModuleMetadata(sym.inferredStdModule)) {
                            for (const auto& fn : mod->exports) {
                                CompletionCandidate c;
                                c.label = fn.name;
                                c.kind = fn.isConstant ? LspCompletionKind::Constant : LspCompletionKind::Function;
                                c.detail = fn.signature + " -> " + fn.returnType;
                                c.documentation = fn.doc + "\n\nPermissions: " + fn.permission + "\nLimits: " + fn.limits;
                                if (!fn.isConstant && snippetSupport) {
                                    c.insertText = fn.name + "($0)";
                                    c.insertTextFormat = 2;
                                } else {
                                    c.insertText = fn.name;
                                }
                                out.push_back(std::move(c));
                            }
                        }
                        return out;
                    }
                    if (!sym.importPath.empty()) {
                        if (auto target = resolveImportedDoc(doc->path, sym.importPath, enc)) {
                            for (const auto& kv : target->exportedSymbols) {
                                const auto& es = target->symbols[static_cast<size_t>(kv.second)];
                                CompletionCandidate c;
                                c.label = es.name;
                                c.kind = (es.kind == LspSymbolKind::Function) ? LspCompletionKind::Function
                                       : (es.kind == LspSymbolKind::Struct) ? LspCompletionKind::Struct
                                       : (es.isConst ? LspCompletionKind::Constant : LspCompletionKind::Variable);
                                c.detail = "exported from " + sym.importPath;
                                c.insertText = (es.kind == LspSymbolKind::Function && snippetSupport)
                                                   ? (es.name + "($0)")
                                                   : es.name;
                                c.insertTextFormat = (es.kind == LspSymbolKind::Function && snippetSupport) ? 2 : 1;
                                out.push_back(std::move(c));
                            }
                            return out;
                        }
                    }
                    if (!sym.inferredStruct.empty()) {
                        for (const auto& s : doc->symbols) {
                            if (s.containerName == sym.inferredStruct) {
                                CompletionCandidate c;
                                c.label = s.name;
                                c.kind = (s.kind == LspSymbolKind::Method) ? LspCompletionKind::Method
                                                                           : LspCompletionKind::Field;
                                c.detail = sym.inferredStruct + "." + s.name;
                                c.insertText = (s.kind == LspSymbolKind::Method && snippetSupport)
                                                   ? (s.name + "($0)")
                                                   : s.name;
                                c.insertTextFormat = (s.kind == LspSymbolKind::Method && snippetSupport) ? 2 : 1;
                                out.push_back(std::move(c));
                            }
                        }
                        return out;
                    }
                }
            }
            return out;
        }
    }

    // Lexical scope symbols
    std::unordered_set<std::string> seen;
    int scopeId = doc->scopeAtOffset(offset);
    int curScope = scopeId;
    int guard = 0;
    while (curScope >= 0 && static_cast<size_t>(curScope) < doc->scopes.size() && guard++ < 512) {
        const auto& sc = doc->scopes[static_cast<size_t>(curScope)];
        for (const auto& kv : sc.bindings) {
            if (!seen.insert(kv.first).second) continue;
            const auto& sym = doc->symbols[static_cast<size_t>(kv.second)];
            CompletionCandidate c;
            c.label = sym.name;
            switch (sym.kind) {
                case LspSymbolKind::Function: c.kind = LspCompletionKind::Function; break;
                case LspSymbolKind::Method: c.kind = LspCompletionKind::Method; break;
                case LspSymbolKind::Struct: c.kind = LspCompletionKind::Struct; break;
                case LspSymbolKind::Module: c.kind = LspCompletionKind::Module; break;
                case LspSymbolKind::Constant: c.kind = LspCompletionKind::Constant; break;
                default: c.kind = LspCompletionKind::Variable; break;
            }
            if (sym.kind == LspSymbolKind::Function) {
                std::string sig = sym.name + "(";
                for (size_t i = 0; i < sym.params.size(); ++i) {
                    if (i > 0) sig += ", ";
                    sig += sym.params[i];
                }
                sig += ")";
                c.detail = sig;
                c.insertText = snippetSupport ? (sym.name + "($0)") : sym.name;
                c.insertTextFormat = snippetSupport ? 2 : 1;
            } else if (!sym.inferredStdModule.empty()) {
                c.detail = "import \"" + sym.inferredStdModule + "\"";
                c.insertText = sym.name;
            } else if (!sym.inferredStruct.empty()) {
                c.detail = sym.inferredStruct;
                c.insertText = sym.name;
            } else {
                c.detail = sym.isConst ? "const" : "local";
                c.insertText = sym.name;
            }
            c.sortText = "0_" + sym.name;
            out.push_back(std::move(c));
        }
        curScope = sc.parentId;
    }

    // Global builtins
    for (const auto& b : globalBuiltinMetadata()) {
        if (!seen.insert(b.name).second) continue;
        CompletionCandidate c;
        c.label = b.name;
        c.kind = LspCompletionKind::Function;
        c.detail = b.signature + " -> " + b.returnType;
        c.documentation = b.doc;
        c.insertText = snippetSupport ? (b.name + "($0)") : b.name;
        c.insertTextFormat = snippetSupport ? 2 : 1;
        c.sortText = "1_" + b.name;
        out.push_back(std::move(c));
    }

    // Keywords
    for (const auto& kw : dragonKeywords()) {
        if (!seen.insert(kw).second) continue;
        CompletionCandidate c;
        c.label = kw;
        c.kind = LspCompletionKind::Keyword;
        c.detail = "keyword";
        c.insertText = kw;
        c.sortText = "2_" + kw;
        out.push_back(std::move(c));
    }

    return out;
}

HoverResult WorkspaceIndex::hover(const std::string& uri, LspPosition pos, PositionEncoding enc) const {
    HoverResult res;
    auto doc = getDocument(uri);
    if (!doc) return res;

    size_t offset = doc->lines.posToOffset(pos, enc);
    const std::string& text = doc->lines.text;

    // Check `alias.member`
    size_t tokStart = offset;
    while (tokStart > 0 && isIdentChar(static_cast<unsigned char>(text[tokStart - 1]))) --tokStart;
    size_t tokEnd = offset;
    while (tokEnd < text.size() && isIdentChar(static_cast<unsigned char>(text[tokEnd]))) ++tokEnd;

    if (tokStart > 0 && text[tokStart - 1] == '.' && tokEnd > tokStart) {
        size_t objEnd = tokStart - 1;
        size_t objStart = objEnd;
        while (objStart > 0 && isIdentChar(static_cast<unsigned char>(text[objStart - 1]))) --objStart;
        std::string objName = text.substr(objStart, objEnd - objStart);
        std::string memberName = text.substr(tokStart, tokEnd - tokStart);
        int sid = doc->lookupInScope(doc->scopeAtOffset(offset), objName);
        if (sid >= 0) {
            const auto& sym = doc->symbols[static_cast<size_t>(sid)];
            if (!sym.inferredStdModule.empty()) {
                if (const auto* fn = findStdlibFunctionMetadata(sym.inferredStdModule, memberName)) {
                    const auto* mod = findStdlibModuleMetadata(sym.inferredStdModule);
                    res.found = true;
                    res.range = {doc->lines.offsetToPos(tokStart, enc), doc->lines.offsetToPos(tokEnd, enc)};
                    res.markdown = "```dragon\n" + fn->signature + " -> " + fn->returnType + "\n```\n" +
                                   fn->doc + "\n\n- **Module:** `" + sym.inferredStdModule + "`" +
                                   (mod ? " (" + mod->maturity + ")" : "") +
                                   "\n- **Permissions:** " + fn->permission +
                                   "\n- **Limits:** " + fn->limits;
                    return res;
                }
            }
            if (!sym.importPath.empty()) {
                if (auto target = resolveImportedDoc(doc->path, sym.importPath, enc)) {
                    auto eit = target->exportedSymbols.find(memberName);
                    if (eit != target->exportedSymbols.end()) {
                        const auto& es = target->symbols[static_cast<size_t>(eit->second)];
                        res.found = true;
                        res.range = {doc->lines.offsetToPos(tokStart, enc), doc->lines.offsetToPos(tokEnd, enc)};
                        res.markdown = "```dragon\n" + es.name + "\n```\nExported from `" + sym.importPath + "`";
                        return res;
                    }
                }
            }
        }
    }

    int refSid = -1;
    bool isDynamic = false;
    const SymbolDecl* sym = doc->findSymbolAtOffset(offset, &refSid, &isDynamic);
    if (sym) {
        res.found = true;
        res.range = {doc->lines.offsetToPos(tokStart, enc), doc->lines.offsetToPos(tokEnd, enc)};
        if (sym->kind == LspSymbolKind::Function || sym->kind == LspSymbolKind::Method) {
            std::string sig = "def " + sym->name + "(";
            for (size_t i = 0; i < sym->params.size(); ++i) {
                if (i > 0) sig += ", ";
                sig += sym->params[i];
            }
            sig += ")";
            res.markdown = "```dragon\n" + sig + "\n```\nDragon Language Symbol";
        } else if (sym->kind == LspSymbolKind::Module) {
            if (const auto* mod = findStdlibModuleMetadata(sym->inferredStdModule)) {
                res.markdown = "```dragon\nimport \"" + mod->name + "\" as " + sym->name +
                               "\n```\n" + mod->summary + "\n\n- **Maturity:** " + mod->maturity +
                               "\n- **Permissions:** " + mod->permission + "\n\nDragon Language Symbol";
            } else {
                res.markdown = "```dragon\nimport \"" + sym->importPath + "\" as " + sym->name +
                               "\n```\nDragon Language Symbol";
            }
        } else if (sym->kind == LspSymbolKind::Struct) {
            res.markdown = "```dragon\nstruct " + sym->name + "\n```\nDragon Language Symbol";
        } else {
            res.markdown = "```dragon\n" + std::string(sym->isConst ? "const " : "let ") + sym->name +
                           (!sym->inferredStruct.empty() ? " /* " + sym->inferredStruct + " */" : "") +
                           "\n```\nDragon Language Symbol";
        }
        return res;
    }

    if (tokEnd > tokStart) {
        std::string word = text.substr(tokStart, tokEnd - tokStart);
        for (const auto& b : globalBuiltinMetadata()) {
            if (b.name == word) {
                res.found = true;
                res.range = {doc->lines.offsetToPos(tokStart, enc), doc->lines.offsetToPos(tokEnd, enc)};
                res.markdown = "```dragon\n" + b.signature + " -> " + b.returnType + "\n```\n" +
                               b.doc + "\n\n- **Permissions:** " + b.permission +
                               "\n- **Limits:** " + b.limits;
                return res;
            }
        }
    }

    return res;
}

SignatureHelpResult WorkspaceIndex::signatureHelp(const std::string& uri,
                                                  LspPosition pos,
                                                  PositionEncoding enc) const {
    SignatureHelpResult res;
    auto doc = getDocument(uri);
    if (!doc) return res;

    size_t offset = doc->lines.posToOffset(pos, enc);
    const CallSiteInfo* best = nullptr;
    size_t bestWidth = SIZE_MAX;
    for (const auto& cs : doc->callSites) {
        if (offset > cs.openParenOffset && offset <= cs.closeParenOffset) {
            size_t w = cs.closeParenOffset - cs.openParenOffset;
            if (w <= bestWidth) {
                bestWidth = w;
                best = &cs;
            }
        }
    }
    if (!best) return res;

    size_t activeParam = 0;
    for (size_t co : best->commaOffsets) {
        if (co < offset) ++activeParam;
    }

    if (!best->moduleAlias.empty()) {
        int sid = doc->lookupInScope(best->scopeId, best->moduleAlias);
        if (sid >= 0 && !doc->symbols[static_cast<size_t>(sid)].inferredStdModule.empty()) {
            if (const auto* fn = findStdlibFunctionMetadata(
                    doc->symbols[static_cast<size_t>(sid)].inferredStdModule, best->memberName)) {
                SignatureInfo si;
                si.label = fn->signature + " -> " + fn->returnType;
                si.documentation = fn->doc;
                res.found = true;
                res.signatures.push_back(std::move(si));
                res.activeParameter = activeParam;
                return res;
            }
        }
    } else if (!best->calleeName.empty()) {
        int sid = doc->lookupInScope(best->scopeId, best->calleeName);
        if (sid >= 0 && doc->symbols[static_cast<size_t>(sid)].kind == LspSymbolKind::Function) {
            const auto& sym = doc->symbols[static_cast<size_t>(sid)];
            SignatureInfo si;
            si.label = sym.name + "(";
            for (size_t i = 0; i < sym.params.size(); ++i) {
                if (i > 0) si.label += ", ";
                si.label += sym.params[i];
                si.parameters.push_back({sym.params[i], ""});
            }
            si.label += ")";
            res.found = true;
            res.signatures.push_back(std::move(si));
            res.activeParameter = sym.params.empty() ? 0 : std::min(activeParam, sym.params.size() - 1);
            return res;
        }
        for (const auto& b : globalBuiltinMetadata()) {
            if (b.name == best->calleeName) {
                SignatureInfo si;
                si.label = b.signature + " -> " + b.returnType;
                si.documentation = b.doc;
                res.found = true;
                res.signatures.push_back(std::move(si));
                res.activeParameter = activeParam;
                return res;
            }
        }
    }
    return res;
}

std::vector<LspLocation> WorkspaceIndex::definition(const std::string& uri,
                                                    LspPosition pos,
                                                    PositionEncoding enc) const {
    std::vector<LspLocation> out;
    auto doc = getDocument(uri);
    if (!doc) return out;

    size_t offset = doc->lines.posToOffset(pos, enc);
    const std::string& text = doc->lines.text;

    // Cross-file `module.exportedSymbol`
    size_t tokStart = offset;
    while (tokStart > 0 && isIdentChar(static_cast<unsigned char>(text[tokStart - 1]))) --tokStart;
    size_t tokEnd = offset;
    while (tokEnd < text.size() && isIdentChar(static_cast<unsigned char>(text[tokEnd]))) ++tokEnd;
    if (tokStart > 0 && text[tokStart - 1] == '.' && tokEnd > tokStart) {
        size_t objEnd = tokStart - 1;
        size_t objStart = objEnd;
        while (objStart > 0 && isIdentChar(static_cast<unsigned char>(text[objStart - 1]))) --objStart;
        std::string objName = text.substr(objStart, objEnd - objStart);
        std::string memberName = text.substr(tokStart, tokEnd - tokStart);
        int sid = doc->lookupInScope(doc->scopeAtOffset(offset), objName);
        if (sid >= 0 && !doc->symbols[static_cast<size_t>(sid)].importPath.empty()) {
            if (auto target = resolveImportedDoc(doc->path, doc->symbols[static_cast<size_t>(sid)].importPath, enc)) {
                auto eit = target->exportedSymbols.find(memberName);
                if (eit != target->exportedSymbols.end()) {
                    const auto& es = target->symbols[static_cast<size_t>(eit->second)];
                    out.push_back({target->uri,
                                   {target->lines.offsetToPos(es.selStartOffset, enc),
                                    target->lines.offsetToPos(es.selEndOffset, enc)}});
                    return out;
                }
            }
        }
    }

    int refSid = -1;
    bool isDynamic = false;
    const SymbolDecl* sym = doc->findSymbolAtOffset(offset, &refSid, &isDynamic);
    if (!sym || isDynamic) return out;

    if (sym->kind == LspSymbolKind::Module && !sym->importPath.empty() && sym->inferredStdModule.empty()) {
        if (auto target = resolveImportedDoc(doc->path, sym->importPath, enc)) {
            out.push_back({target->uri, {{0, 0}, {0, 0}}});
            return out;
        }
    }

    out.push_back({doc->uri,
                   {doc->lines.offsetToPos(sym->selStartOffset, enc),
                    doc->lines.offsetToPos(sym->selEndOffset, enc)}});
    return out;
}

std::vector<LspLocation> WorkspaceIndex::references(const std::string& uri,
                                                    LspPosition pos,
                                                    bool includeDeclaration,
                                                    PositionEncoding enc) const {
    std::vector<LspLocation> out;
    auto doc = getDocument(uri);
    if (!doc) return out;

    size_t offset = doc->lines.posToOffset(pos, enc);
    int refSid = -1;
    bool isDynamic = false;
    const SymbolDecl* sym = doc->findSymbolAtOffset(offset, &refSid, &isDynamic);
    if (!sym || isDynamic) return out;

    if (includeDeclaration) {
        out.push_back({doc->uri,
                       {doc->lines.offsetToPos(sym->selStartOffset, enc),
                        doc->lines.offsetToPos(sym->selEndOffset, enc)}});
    }
    for (const auto& r : doc->refs) {
        if (r.symbolId == sym->id) {
            out.push_back({doc->uri,
                           {doc->lines.offsetToPos(r.startOffset, enc),
                            doc->lines.offsetToPos(r.endOffset, enc)}});
        }
    }
    return out;
}

std::vector<DocumentHighlightInfo> WorkspaceIndex::documentHighlight(const std::string& uri,
                                                                     LspPosition pos,
                                                                     PositionEncoding enc) const {
    std::vector<DocumentHighlightInfo> out;
    auto doc = getDocument(uri);
    if (!doc) return out;

    size_t offset = doc->lines.posToOffset(pos, enc);
    int refSid = -1;
    bool isDynamic = false;
    const SymbolDecl* sym = doc->findSymbolAtOffset(offset, &refSid, &isDynamic);
    if (!sym || isDynamic) return out;

    out.push_back({{doc->lines.offsetToPos(sym->selStartOffset, enc),
                    doc->lines.offsetToPos(sym->selEndOffset, enc)},
                   3});
    for (const auto& r : doc->refs) {
        if (r.symbolId == sym->id) {
            out.push_back({{doc->lines.offsetToPos(r.startOffset, enc),
                            doc->lines.offsetToPos(r.endOffset, enc)},
                           r.isWrite ? 3 : 2});
        }
    }
    return out;
}

std::vector<DocumentSymbolInfo> WorkspaceIndex::documentSymbols(const std::string& uri,
                                                                PositionEncoding enc) const {
    std::vector<DocumentSymbolInfo> out;
    auto doc = getDocument(uri);
    if (!doc || !doc->parseSucceeded) return out;

    std::unordered_map<std::string, size_t> structIdx;
    for (const auto& sym : doc->symbols) {
        if (sym.scopeId != 0 && sym.containerName.empty()) continue;
        DocumentSymbolInfo info;
        info.name = sym.name;
        info.kind = sym.kind;
        info.range = {doc->lines.offsetToPos(sym.startOffset, enc),
                      doc->lines.offsetToPos(sym.endOffset, enc)};
        info.selectionRange = {doc->lines.offsetToPos(sym.selStartOffset, enc),
                               doc->lines.offsetToPos(sym.selEndOffset, enc)};
        if (sym.kind == LspSymbolKind::Function || sym.kind == LspSymbolKind::Method) {
            std::string sig = "(";
            for (size_t i = 0; i < sym.params.size(); ++i) {
                if (i > 0) sig += ", ";
                sig += sym.params[i];
            }
            sig += ")";
            info.detail = sig;
        }
        if (!sym.containerName.empty()) {
            auto sit = structIdx.find(sym.containerName);
            if (sit != structIdx.end()) {
                out[sit->second].children.push_back(std::move(info));
                continue;
            }
        }
        if (sym.kind == LspSymbolKind::Struct) {
            structIdx[sym.name] = out.size();
        }
        out.push_back(std::move(info));
    }
    return out;
}

std::vector<WorkspaceSymbolInfo> WorkspaceIndex::workspaceSymbols(const std::string& query,
                                                                  PositionEncoding enc) const {
    std::vector<WorkspaceSymbolInfo> out;
    std::string qLower = query;
    std::transform(qLower.begin(), qLower.end(), qLower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    auto scanDoc = [&](const std::shared_ptr<DocumentAnalysis>& doc) {
        if (!doc) return;
        for (const auto& sym : doc->symbols) {
            if (sym.scopeId != 0 && sym.containerName.empty()) continue;
            if (!qLower.empty()) {
                std::string nLower = sym.name;
                std::transform(nLower.begin(), nLower.end(), nLower.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (nLower.find(qLower) == std::string::npos) continue;
            }
            WorkspaceSymbolInfo ws;
            ws.name = sym.name;
            ws.kind = sym.kind;
            ws.containerName = sym.containerName;
            ws.location = {doc->uri,
                           {doc->lines.offsetToPos(sym.selStartOffset, enc),
                            doc->lines.offsetToPos(sym.selEndOffset, enc)}};
            out.push_back(std::move(ws));
            if (out.size() >= 256) return;
        }
    };

    for (const auto& kv : openDocs_) {
        scanDoc(kv.second);
        if (out.size() >= 256) return out;
    }
    for (const auto& kv : diskDocs_) {
        if (openDocs_.find(kv.first) != openDocs_.end()) continue;
        scanDoc(kv.second);
        if (out.size() >= 256) return out;
    }
    return out;
}

std::vector<uint32_t> WorkspaceIndex::semanticTokens(const std::string& uri,
                                                     PositionEncoding enc) const {
    std::vector<uint32_t> data;
    auto doc = getDocument(uri);
    if (!doc) return data;

    struct RawToken {
        size_t line;
        size_t col;
        size_t len;
        uint32_t type;
        uint32_t mods;
    };
    std::vector<RawToken> items;

    auto mapKind = [](LspSymbolKind k) -> uint32_t {
        switch (k) {
            case LspSymbolKind::Module: return 0;   // namespace
            case LspSymbolKind::Struct: return 3;   // struct
            case LspSymbolKind::Function: return 7; // function
            case LspSymbolKind::Method: return 8;   // method
            case LspSymbolKind::Field: return 6;    // property
            default: return 5;                      // variable
        }
    };

    std::unordered_map<size_t, std::pair<uint32_t, uint32_t>> identHints;
    for (const auto& sym : doc->symbols) {
        if (sym.selEndOffset > sym.selStartOffset) {
            uint32_t t = mapKind(sym.kind);
            if (!sym.containerName.empty() && sym.kind == LspSymbolKind::Variable) t = 4; // parameter
            uint32_t mods = 1; // declaration
            if (sym.isConst) mods |= 2;
            identHints[sym.selStartOffset] = {t, mods};
        }
    }
    for (const auto& r : doc->refs) {
        if (r.symbolId >= 0 && static_cast<size_t>(r.symbolId) < doc->symbols.size()) {
            const auto& sym = doc->symbols[static_cast<size_t>(r.symbolId)];
            uint32_t t = mapKind(sym.kind);
            if (!sym.containerName.empty() && sym.kind == LspSymbolKind::Variable) t = 4;
            uint32_t mods = sym.isConst ? 2u : 0u;
            identHints[r.startOffset] = {t, mods};
        }
    }

    for (const auto& tok : doc->tokens) {
        if (tok.span.endOffset <= tok.span.startOffset) continue;
        uint32_t t = 99;
        uint32_t mods = 0;
        if (tok.type >= TokenType::KW_LET && tok.type <= TokenType::KW_AS) {
            t = 9; // keyword
        } else if (tok.type == TokenType::STRING_LITERAL) {
            t = 10; // string
        } else if (tok.type == TokenType::INT_LITERAL || tok.type == TokenType::FLOAT_LITERAL) {
            t = 11; // number
        } else if (tok.type == TokenType::IDENTIFIER) {
            auto it = identHints.find(tok.span.startOffset);
            if (it != identHints.end()) {
                t = it->second.first;
                mods = it->second.second;
            } else {
                t = 5; // variable
            }
        }
        if (t == 99) continue;

        LspPosition sp = doc->lines.offsetToPos(tok.span.startOffset, enc);
        LspPosition ep = doc->lines.offsetToPos(tok.span.endOffset, enc);
        if (sp.line != ep.line || ep.character <= sp.character) continue;
        items.push_back({sp.line, sp.character, ep.character - sp.character, t, mods});
    }

    std::sort(items.begin(), items.end(), [](const RawToken& a, const RawToken& b) {
        if (a.line != b.line) return a.line < b.line;
        return a.col < b.col;
    });

    uint32_t prevLine = 0;
    uint32_t prevCol = 0;
    for (const auto& it : items) {
        uint32_t line = static_cast<uint32_t>(it.line);
        uint32_t col = static_cast<uint32_t>(it.col);
        uint32_t dLine = line - prevLine;
        uint32_t dCol = (dLine == 0) ? (col - prevCol) : col;
        data.push_back(dLine);
        data.push_back(dCol);
        data.push_back(static_cast<uint32_t>(it.len));
        data.push_back(it.type);
        data.push_back(it.mods);
        prevLine = line;
        prevCol = col;
    }
    return data;
}

PrepareRenameResult WorkspaceIndex::prepareRename(const std::string& uri,
                                                  LspPosition pos,
                                                  PositionEncoding enc) const {
    PrepareRenameResult res;
    auto doc = getDocument(uri);
    if (!doc) {
        res.reason = "Document is not open";
        return res;
    }
    if (!doc->parseSucceeded) {
        res.reason = "Cannot safely rename while document has syntax errors";
        return res;
    }
    size_t offset = doc->lines.posToOffset(pos, enc);
    int refSid = -1;
    bool isDynamic = false;
    const SymbolDecl* sym = doc->findSymbolAtOffset(offset, &refSid, &isDynamic);
    if (!sym || isDynamic) {
        res.reason = isDynamic
                         ? "Cannot safely rename dynamically resolved member expression"
                         : "No renameable symbol at cursor";
        return res;
    }
    if (!isPathContained(doc->path, rootPath_)) {
        res.reason = "Document is outside authorized workspace root";
        return res;
    }
    res.canRename = true;
    res.placeholder = sym->name;
    res.range = {doc->lines.offsetToPos(sym->selStartOffset, enc),
                 doc->lines.offsetToPos(sym->selEndOffset, enc)};
    return res;
}

RenameResult WorkspaceIndex::rename(const std::string& uri,
                                    LspPosition pos,
                                    const std::string& newName,
                                    PositionEncoding enc) const {
    RenameResult res;
    if (!isValidIdentifierName(newName)) {
        res.errorMessage = "Invalid Dragon identifier '" + newName + "'";
        return res;
    }
    auto prep = prepareRename(uri, pos, enc);
    if (!prep.canRename) {
        res.errorMessage = prep.reason;
        return res;
    }
    auto doc = getDocument(uri);
    size_t offset = doc->lines.posToOffset(pos, enc);
    int refSid = -1;
    bool isDynamic = false;
    const SymbolDecl* sym = doc->findSymbolAtOffset(offset, &refSid, &isDynamic);
    if (!sym) {
        res.errorMessage = "Symbol not found";
        return res;
    }

    // Conflict check in target scope
    if (sym->scopeId >= 0 && static_cast<size_t>(sym->scopeId) < doc->scopes.size()) {
        const auto& bindings = doc->scopes[static_cast<size_t>(sym->scopeId)].bindings;
        auto it = bindings.find(newName);
        if (it != bindings.end() && it->second != sym->id) {
            res.errorMessage = "Rename conflict: '" + newName + "' is already declared in the same scope";
            return res;
        }
    }

    std::vector<TextEditInfo> edits;
    edits.push_back({{doc->lines.offsetToPos(sym->selStartOffset, enc),
                      doc->lines.offsetToPos(sym->selEndOffset, enc)},
                     newName});
    for (const auto& r : doc->refs) {
        if (r.symbolId == sym->id) {
            edits.push_back({{doc->lines.offsetToPos(r.startOffset, enc),
                              doc->lines.offsetToPos(r.endOffset, enc)},
                             newName});
        }
    }
    res.ok = true;
    res.changes[doc->uri] = std::move(edits);
    return res;
}

std::vector<CodeActionInfo> WorkspaceIndex::codeActions(const std::string& uri,
                                                        LspRange range,
                                                        const std::vector<LspDiagnostic>& clientDiagnostics,
                                                        PositionEncoding enc) const {
    std::vector<CodeActionInfo> out;
    auto doc = getDocument(uri);
    if (!doc) return out;
    (void)range;
    (void)enc;

    // Conservative quick fixes based on confirmed diagnostics:
    // 1. Unknown stdlib module with close prefix -> suggest valid module
    for (const auto& d : doc->diagnostics) {
        if (d.code == "unknown-stdlib-module") {
            for (const auto& mod : allStdlibModuleMetadata()) {
                if (d.message.find("'" + mod.name) != std::string::npos) continue;
                // Check if typed string shares at least 5 chars like "std/m"
                auto q1 = d.message.find('\'');
                auto q2 = d.message.rfind('\'');
                if (q1 != std::string::npos && q2 > q1 + 1) {
                    std::string bad = d.message.substr(q1 + 1, q2 - q1 - 1);
                    if (bad.size() >= 5 && mod.name.rfind(bad, 0) == 0) {
                        CodeActionInfo act;
                        act.title = "Replace with '" + mod.name + "'";
                        act.uri = uri;
                        act.edits.push_back({d.range, "\"" + mod.name + "\""});
                        out.push_back(std::move(act));
                    }
                }
            }
        }
    }
    (void)clientDiagnostics;
    return out;
}

} // namespace lsp
} // namespace dragon
