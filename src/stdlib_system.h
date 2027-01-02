#ifndef DRAGON_STDLIB_SYSTEM_H
#define DRAGON_STDLIB_SYSTEM_H

#include "diagnostic.h"
#include "value.h"
#include <string>

namespace dragon {

class Interpreter;

// Populates std/net, std/http, std/system, or std/process.
// Returns true if `name` is one of these networking/system modules.
bool populateSystemStdlibModule(Interpreter& interpreter,
                                const std::string& name,
                                const ModulePtr& mod,
                                const SourceSpan& span);

} // namespace dragon

#endif // DRAGON_STDLIB_SYSTEM_H
