#ifndef DRAGON_BUILTINS_H
#define DRAGON_BUILTINS_H

#include "environment.h"
#include <memory>

namespace dragon {

void registerStdlib(const std::shared_ptr<Environment>& globals);

} // namespace dragon

#endif // DRAGON_BUILTINS_H
