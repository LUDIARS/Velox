// Domain: foundation
#include "velox/base/log.h"

#include <cstdio>

namespace velox::base {

void log_error(std::string_view message) noexcept {
    std::fprintf(stderr, "Velox: %.*s\n", static_cast<int>(message.size()), message.data());
}

} // namespace velox::base
