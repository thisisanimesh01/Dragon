#ifndef DRAGON_STDLIB_MODULES_H
#define DRAGON_STDLIB_MODULES_H

#include "value.h"
#include <string>

namespace dragon {

class Interpreter;

ModulePtr createStdlibModule(Interpreter& interpreter,
                             const std::string& name,
                             const SourceSpan& span);

} // namespace dragon

#endif // DRAGON_STDLIB_MODULES_H
