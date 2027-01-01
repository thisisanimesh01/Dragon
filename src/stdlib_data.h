#ifndef DRAGON_STDLIB_DATA_H
#define DRAGON_STDLIB_DATA_H

#include "diagnostic.h"
#include "value.h"
#include <string>

namespace dragon {

class Interpreter;

// Populates std/bytes, std/encoding, std/csv, std/regex, or std/statistics.
// Returns true if `name` is one of these data-processing modules.
bool populateDataStdlibModule(Interpreter& interpreter,
                              const std::string& name,
                              const ModulePtr& mod,
                              const SourceSpan& span);

} // namespace dragon

#endif // DRAGON_STDLIB_DATA_H
