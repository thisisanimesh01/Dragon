#ifndef DRAGON_LSP_ANALYSIS_H
#define DRAGON_LSP_ANALYSIS_H

#include "ast.h"
#include "diagnostic.h"
#include "lexer.h"
#include "stdlib_metadata.h"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace dragon {
namespace lsp {

enum class PositionEncoding {
    Utf16,
    Utf8
};

struct LspPosition {
    size_t line = 0;      // 0-based
    size_t character = 0; // 0-based in negotiated encoding (UTF-16 or UTF-8)
};

struct LspRange {
    LspPosition start;
    LspPosition end;
};

struct LspLocation {
    std::string uri;
    LspRange range;
};

struct LspDiagnostic {
    LspRange range;
    int severity = 1; // 1=Error, 2=Warning, 3=Info, 4=Hint
    std::string code;
    std::string source = "dragon";
    std::string message;
};

enum class LspSymbolKind {
    File = 1,
    Module = 2,
    Namespace = 3,
    Package = 4,
    Class = 5,
    Method = 6,
    Property = 7,
    Field = 8,
    Constructor = 9,
    Enum = 10,
    Interface = 11,
    Function = 12,
    Variable = 13,
    Constant = 14,
    Struct = 23
};

enum class LspCompletionKind {
    Text = 1,
    Method = 2,
    Function = 3,
    Constructor = 4,
    Field = 5,
    Variable = 6,
    Class = 7,
    Interface = 8,
    Module = 9,
    Property = 10,
    Keyword = 14,
    Snippet = 15,
    Constant = 21,
    Struct = 22
};

struct CompletionCandidate {
    std::string label;
    LspCompletionKind kind = LspCompletionKind::Variable;
    std::string detail;
    std::string documentation;
    std::string insertText;
    int insertTextFormat = 1; // 1=PlainText, 2=Snippet
    std::string sortText;
};

struct HoverResult {
    bool found = false;
    std::string markdown;
    LspRange range;
};

struct SignatureParamInfo {
    std::string label;
    std::string documentation;
};

struct SignatureInfo {
    std::string label;
    std::string documentation;
    std::vector<SignatureParamInfo> parameters;
};

struct SignatureHelpResult {
    bool found = false;
    std::vector<SignatureInfo> signatures;
    size_t activeSignature = 0;
    size_t activeParameter = 0;
};

struct DocumentSymbolInfo {
    std::string name;
    std::string detail;
    LspSymbolKind kind = LspSymbolKind::Variable;
    LspRange range;
    LspRange selectionRange;
    std::vector<DocumentSymbolInfo> children;
};

struct WorkspaceSymbolInfo {
    std::string name;
    LspSymbolKind kind = LspSymbolKind::Variable;
    std::string containerName;
    LspLocation location;
};

struct DocumentHighlightInfo {
    LspRange range;
    int kind = 1; // 1=Text, 2=Read, 3=Write
};

struct TextEditInfo {
    LspRange range;
    std::string newText;
};

struct RenameResult {
    bool ok = false;
    std::string errorMessage;
    std::unordered_map<std::string, std::vector<TextEditInfo>> changes; // uri -> edits
};

struct PrepareRenameResult {
    bool canRename = false;
    std::string reason;
    LspRange range;
    std::string placeholder;
};

struct CodeActionInfo {
    std::string title;
    std::string kind = "quickfix";
    std::string uri;
    std::vector<TextEditInfo> edits;
};

struct SymbolDecl {
    int id = -1;
    std::string name;
    LspSymbolKind kind = LspSymbolKind::Variable;
    bool isConst = false;
    bool isExported = false;
    bool isVariadic = false;
    size_t minArity = 0;
    size_t maxArity = 0;
    std::vector<std::string> params;
    std::string importPath;
    std::string inferredStdModule;
    std::string inferredStruct;
    std::string doc;
    std::string containerName;
    int scopeId = 0;
    size_t startOffset = 0;
    size_t endOffset = 0;
    size_t selStartOffset = 0;
    size_t selEndOffset = 0;
};

struct SymbolRef {
    int symbolId = -1;
    std::string name;
    int scopeId = 0;
    size_t startOffset = 0;
    size_t endOffset = 0;
    bool isWrite = false;
    bool isDynamicMember = false;
};

struct ScopeNode {
    int id = 0;
    int parentId = -1;
    size_t startOffset = 0;
    size_t endOffset = 0;
    std::unordered_map<std::string, int> bindings; // name -> symbolId
};

struct ImportInfo {
    std::string path;
    std::string alias;
    bool isStdModule = false;
    std::string resolvedUri;
    size_t startOffset = 0;
    size_t endOffset = 0;
};

struct CallSiteInfo {
    std::string calleeName;
    std::string moduleAlias;
    std::string memberName;
    size_t openParenOffset = 0;
    size_t closeParenOffset = 0;
    std::vector<size_t> commaOffsets;
    size_t argCount = 0;
    int scopeId = 0;
};

struct LineIndex {
    std::vector<size_t> lineStarts; // byte offsets of each 0-based line start
    std::string text;

    void build(const std::string& src);
    size_t lineCount() const noexcept { return lineStarts.size(); }
    std::string lineSlice(size_t line0) const;
    LspPosition offsetToPos(size_t offset, PositionEncoding enc) const;
    size_t posToOffset(LspPosition pos, PositionEncoding enc) const;
};

// UTF-8 / UTF-16 helpers
size_t utf8ColToUtf16(const std::string& lineText, size_t utf8ByteCol);
size_t utf16ColToUtf8(const std::string& lineText, size_t utf16Col);

// URI / Path helpers
std::string uriToPath(const std::string& uri);
std::string pathToUri(const std::string& path);
bool isPathContained(const std::string& candidatePath, const std::string& rootPath);
std::string applyIncrementalEdit(const std::string& original,
                                 LspRange range,
                                 const std::string& newText,
                                 PositionEncoding enc);

struct DocumentAnalysis {
    static constexpr size_t kMaxDocBytes = 1024 * 1024; // 1 MiB
    static constexpr size_t kMaxSymbolsPerDoc = 4096;

    std::string uri;
    std::string path;
    int64_t version = 0;
    bool truncated = false;
    bool parseSucceeded = false;

    LineIndex lines;
    std::vector<Token> tokens;
    std::vector<LspDiagnostic> diagnostics;
    std::vector<ScopeNode> scopes;
    std::vector<SymbolDecl> symbols;
    std::vector<SymbolRef> refs;
    std::vector<ImportInfo> imports;
    std::vector<CallSiteInfo> callSites;
    std::unordered_map<std::string, int> exportedSymbols; // name -> symbolId
    std::unordered_map<std::string, int> structSymbols;   // name -> symbolId

    int scopeAtOffset(size_t offset) const;
    int lookupInScope(int scopeId, const std::string& name) const;
    const SymbolDecl* findSymbolAtOffset(size_t offset, int* outRefSymbolId = nullptr, bool* outDynamic = nullptr) const;
};

std::shared_ptr<DocumentAnalysis> analyzeDocument(const std::string& uri,
                                                  const std::string& text,
                                                  int64_t version,
                                                  PositionEncoding enc);

class WorkspaceIndex {
public:
    static constexpr size_t kMaxIndexedDocs = 512;
    static constexpr size_t kMaxWorkspaceDepth = 8;

    void setRootUri(const std::string& rootUri, PositionEncoding enc);
    const std::string& rootPath() const noexcept { return rootPath_; }

    std::shared_ptr<DocumentAnalysis> openDocument(const std::string& uri,
                                                   const std::string& text,
                                                   int64_t version,
                                                   PositionEncoding enc);
    std::shared_ptr<DocumentAnalysis> updateDocument(const std::string& uri,
                                                     const std::string& text,
                                                     int64_t version,
                                                     PositionEncoding enc);
    void closeDocument(const std::string& uri, PositionEncoding enc);
    std::shared_ptr<DocumentAnalysis> getDocument(const std::string& uri) const;

    void indexWorkspace(PositionEncoding enc);
    void handleWatchedFileChange(const std::string& uri, int changeType, PositionEncoding enc);

    std::vector<CompletionCandidate> complete(const std::string& uri,
                                              LspPosition pos,
                                              PositionEncoding enc,
                                              bool snippetSupport) const;
    HoverResult hover(const std::string& uri, LspPosition pos, PositionEncoding enc) const;
    SignatureHelpResult signatureHelp(const std::string& uri, LspPosition pos, PositionEncoding enc) const;
    std::vector<LspLocation> definition(const std::string& uri, LspPosition pos, PositionEncoding enc) const;
    std::vector<LspLocation> references(const std::string& uri,
                                        LspPosition pos,
                                        bool includeDeclaration,
                                        PositionEncoding enc) const;
    std::vector<DocumentHighlightInfo> documentHighlight(const std::string& uri,
                                                         LspPosition pos,
                                                         PositionEncoding enc) const;
    std::vector<DocumentSymbolInfo> documentSymbols(const std::string& uri, PositionEncoding enc) const;
    std::vector<WorkspaceSymbolInfo> workspaceSymbols(const std::string& query, PositionEncoding enc) const;
    std::vector<uint32_t> semanticTokens(const std::string& uri, PositionEncoding enc) const;
    PrepareRenameResult prepareRename(const std::string& uri, LspPosition pos, PositionEncoding enc) const;
    RenameResult rename(const std::string& uri,
                        LspPosition pos,
                        const std::string& newName,
                        PositionEncoding enc) const;
    std::vector<CodeActionInfo> codeActions(const std::string& uri,
                                            LspRange range,
                                            const std::vector<LspDiagnostic>& clientDiagnostics,
                                            PositionEncoding enc) const;

    size_t indexedCount() const noexcept { return openDocs_.size() + diskDocs_.size(); }

private:
    std::string rootPath_;
    std::unordered_map<std::string, std::shared_ptr<DocumentAnalysis>> openDocs_;
    std::unordered_map<std::string, std::shared_ptr<DocumentAnalysis>> diskDocs_;

    std::shared_ptr<DocumentAnalysis> resolveImportedDoc(const std::string& importerPath,
                                                         const std::string& importPath,
                                                         PositionEncoding enc) const;
    std::string resolveImportUri(const std::string& importerPath, const std::string& importPath) const;
};

} // namespace lsp
} // namespace dragon

#endif // DRAGON_LSP_ANALYSIS_H
