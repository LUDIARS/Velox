// Domain: platform
#include "velox/platform/secret.h"

namespace velox::platform {

std::optional<std::string> load_secret(std::string_view) { return std::nullopt; }

std::expected<void, std::string> store_secret(std::string_view, std::string_view) {
    return std::unexpected("この OS では鍵を保存できないので、Velox を終わるまでだけ使います");
}

void forget_secret(std::string_view) {}

} // namespace velox::platform
