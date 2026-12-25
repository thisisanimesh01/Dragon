#ifndef DRAGON_PKG_MANAGER_H
#define DRAGON_PKG_MANAGER_H

#include <string>
#include <unordered_map>
#include <vector>

namespace dragon {

struct PackageDep {
    std::string name;
    std::string version;
    std::string path;
    std::string integrityHash;
};

struct PackageManifest {
    std::string name;
    std::string version = "0.1.0";
    std::string entry = "src/main.drn";
    std::vector<PackageDep> dependencies;
};

class PackageManager {
public:
    static int initProject(const std::string& dir, const std::string& name);
    static int addDependency(const std::string& dir, const std::string& depName, const std::string& depPath);
    static int removeDependency(const std::string& dir, const std::string& depName);
    static int installDependencies(const std::string& dir);
    static int listDependencies(const std::string& dir);
    static int runProject(const std::string& dir, bool useVm);
    static int testProject(const std::string& dir);
    static int buildProject(const std::string& dir);

    static PackageManifest loadManifest(const std::string& tomlPath);
    static void saveManifest(const std::string& tomlPath, const PackageManifest& manifest);
    static std::vector<PackageDep> resolveDependencies(const std::string& projectDir,
                                                       const PackageManifest& rootManifest);
};

} // namespace dragon

#endif // DRAGON_PKG_MANAGER_H
