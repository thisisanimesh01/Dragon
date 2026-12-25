#ifndef DRAGON_LSP_H
#define DRAGON_LSP_H

#include <iostream>
#include <string>
#include <unordered_map>

namespace dragon {

class DragonLspServer {
public:
    int run(std::istream& in = std::cin, std::ostream& out = std::cout);
    std::string handleMessage(const std::string& jsonBody, std::ostream& out);

private:
    std::unordered_map<std::string, std::string> documents_;
    bool shutdownRequested_ = false;

    void publishDiagnostics(const std::string& uri, const std::string& text, std::ostream& out);
};

} // namespace dragon

#endif // DRAGON_LSP_H
