#ifndef DRAGON_STDLIB_CONCURRENCY_H
#define DRAGON_STDLIB_CONCURRENCY_H

#include "diagnostic.h"
#include "value.h"
#include <string>

namespace dragon {

class Interpreter;

// Populates std/task or std/channel.
// Returns true if `name` is one of these concurrency modules.
bool populateConcurrencyStdlibModule(Interpreter& interpreter,
                                     const std::string& name,
                                     const ModulePtr& mod,
                                     const SourceSpan& span);

} // namespace dragon

#endif // DRAGON_STDLIB_CONCURRENCY_H
