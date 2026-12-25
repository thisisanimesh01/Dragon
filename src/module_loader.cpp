#include "module_loader.h"

#include "interpreter.h"
#include "lexer.h"
#include "parser.h"
#include "semantic.h"
#include "stdlib_modules.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace dragon {

namespace {

bool isWithinRoot(const fs::path& target, const fs::path& root) {
    std::error_code ec;
    fs::path canonTarget = fs::weakly_canonical(target, ec);
    if (ec) return false;
    fs::path canonRoot = fs::weakly_canonical(root, ec);
    if (ec) return false;

    auto itT = canonTarget.begin();
    auto itR = canonRoot.begin();
    for (; itR != canonRoot.end(); ++itR, ++itT) {
        if (itT == canonTarget.end() || *itT != *itR) {
            return false;
        }
    }
    return true;
}

} // namespace

ModuleLoader::ModuleLoader(std::string sandboxRoot, std::vector<std::string> searchPaths)
    : sandboxRoot_(std::move(sandboxRoot)), searchPaths_(std::move(searchPaths)) {}

void ModuleLoader::setSandboxRoot(const std::string& root) {
    sandboxRoot_ = root;
}

void ModuleLoader::addSearchPath(const std::string& path) {
    searchPaths_.push_back(path);
}

bool ModuleLoader::isPathAllowed(const std::string& canonicalPath) const {
    if (sandboxRoot_.empty()) return true;
    return isWithinRoot(fs::path(canonicalPath), fs::path(sandboxRoot_));
}

std::string ModuleLoader::defaultAliasFor(const std::string& importPath) {
    fs::path p(importPath);
    std::string stem = p.stem().string();
    if (stem.empty()) return "module";
    for (char& c : stem) {
        if (c == '-' || c == '.') c = '_';
    }
    return stem;
}

std::string ModuleLoader::resolvePath(const std::string& importPath,
                                      const std::string& importerFile,
                                      const SourceSpan& span) const {
    if (importPath.find("://") != std::string::npos) {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Remote module imports are not supported: '" + importPath + "'");
    }

    fs::path req(importPath);
    if (req.extension().empty()) {
        req += ".drn";
    }

    std::vector<fs::path> candidates;
    if (req.is_absolute()) {
        candidates.push_back(req);
    } else {
        fs::path baseDir = fs::current_path();
        if (!importerFile.empty() && importerFile[0] != '<') {
            fs::path impPath(importerFile);
            if (impPath.has_parent_path()) {
                baseDir = impPath.parent_path();
            }
        }
        candidates.push_back(baseDir / req);
        for (const auto& sp : searchPaths_) {
            candidates.push_back(fs::path(sp) / req);
        }
        candidates.push_back(fs::current_path() / "dragon_modules" / req);
    }

    for (const auto& cand : candidates) {
        std::error_code ec;
        if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
            fs::path canon = fs::weakly_canonical(cand, ec);
            if (ec) {
                throw DragonError(ErrorCategory::Runtime, span,
                                  "Failed to canonicalize module path: " + cand.string());
            }
            if (!sandboxRoot_.empty() && !isWithinRoot(canon, fs::path(sandboxRoot_))) {
                throw DragonError(ErrorCategory::Runtime, span,
                                  "Module import escapes sandbox root '" + sandboxRoot_ + "': " + canon.string());
            }
            return canon.string();
        }
    }

    throw DragonError(ErrorCategory::Runtime, span,
                      "Module not found: '" + importPath + "'");
}

ModulePtr ModuleLoader::loadModule(Interpreter& interpreter,
                                   const std::string& importPath,
                                   const std::string& importerFile,
                                   const SourceSpan& span) {
    if (importPath.rfind("std/", 0) == 0) {
        auto it = cache_.find(importPath);
        if (it != cache_.end()) {
            return it->second;
        }
        ModulePtr stdMod = createStdlibModule(interpreter, importPath, span);
        cache_[importPath] = stdMod;
        return stdMod;
    }

    std::string canonPath = resolvePath(importPath, importerFile, span);

    auto cacheIt = cache_.find(canonPath);
    if (cacheIt != cache_.end()) {
        return cacheIt->second;
    }

    if (std::find(loadingStack_.begin(), loadingStack_.end(), canonPath) != loadingStack_.end()) {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Circular module import detected: " + canonPath);
    }

    std::ifstream file(canonPath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Could not open module: " + canonPath);
    }
    std::streamsize sz = file.tellg();
    constexpr size_t kMaxModuleBytes = 16ULL * 1024ULL * 1024ULL;
    if (sz < 0 || static_cast<size_t>(sz) > kMaxModuleBytes) {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Imported module exceeds maximum 16 MiB size limit: " + canonPath);
    }
    file.seekg(0, std::ios::beg);
    std::string source(static_cast<size_t>(sz), '\0');
    if (sz > 0 && !file.read(&source[0], sz)) {
        throw DragonError(ErrorCategory::Runtime, span,
                          "Failed to read module: " + canonPath);
    }

    loadingStack_.push_back(canonPath);
    struct StackPopGuard {
        std::vector<std::string>& s;
        ~StackPopGuard() { if (!s.empty()) s.pop_back(); }
    } popGuard{loadingStack_};

    auto tokens = tokenize(source, canonPath);
    auto program = std::make_shared<Program>(parse(tokens));
    SemanticAnalyzer sem;
    sem.analyze(*program);
    keptPrograms_.push_back(program);

    auto mod = std::make_shared<ModuleData>();
    mod->name = defaultAliasFor(importPath);
    mod->canonicalPath = canonPath;

    interpreter.executeModule(*program, mod);
    cache_[canonPath] = mod;
    return mod;
}

} // namespace dragon
