#ifndef DRAGON_MODULE_LOADER_H
#define DRAGON_MODULE_LOADER_H

#include "ast.h"
#include "diagnostic.h"
#include "value.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace dragon {

class Interpreter;

class ModuleLoader {
public:
    explicit ModuleLoader(std::string sandboxRoot = "",
                          std::vector<std::string> searchPaths = {});

    ModulePtr loadModule(Interpreter& interpreter,
                         const std::string& importPath,
                         const std::string& importerFile,
                         const SourceSpan& span);

    void setSandboxRoot(const std::string& root);
    void addSearchPath(const std::string& path);
    const std::string& sandboxRoot() const { return sandboxRoot_; }
    bool isPathAllowed(const std::string& canonicalPath) const;
    const std::unordered_map<std::string, ModulePtr>& cache() const { return cache_; }

    static std::string defaultAliasFor(const std::string& importPath);

private:
    std::string sandboxRoot_;
    std::vector<std::string> searchPaths_;
    std::unordered_map<std::string, ModulePtr> cache_;
    std::vector<std::string> loadingStack_;
    std::vector<std::shared_ptr<Program>> keptPrograms_;

    std::string resolvePath(const std::string& importPath,
                            const std::string& importerFile,
                            const SourceSpan& span) const;
};

} // namespace dragon

#endif // DRAGON_MODULE_LOADER_H
