#ifndef DRAGON_STDLIB_METADATA_H
#define DRAGON_STDLIB_METADATA_H

#include <string>
#include <vector>

namespace dragon {

struct StdlibFunctionMeta {
    std::string name;
    std::string signature;
    std::string returnType;
    std::string doc;
    std::string permission; // empty if none required
    std::string limits;
    size_t minArity = 0;
    size_t maxArity = 0;
    bool isConstant = false;
};

struct StdlibModuleMeta {
    std::string name;       // e.g. "std/math"
    std::string maturity;   // "stable" | "experimental"
    std::string permission; // default module permission requirement
    std::string summary;
    std::vector<StdlibFunctionMeta> exports;
};

const std::vector<StdlibModuleMeta>& allStdlibModuleMetadata();
const StdlibModuleMeta* findStdlibModuleMetadata(const std::string& moduleName);
const StdlibFunctionMeta* findStdlibFunctionMetadata(const std::string& moduleName, const std::string& fnName);
const std::vector<StdlibFunctionMeta>& globalBuiltinMetadata();

} // namespace dragon

#endif // DRAGON_STDLIB_METADATA_H
