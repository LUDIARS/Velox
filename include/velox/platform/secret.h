// Domain: platform
// 鍵の置き場所。Windows は資格情報マネージャー。ほかの OS にはまだ無く、保存できない。
#pragma once
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace velox::platform {

/// 保存してあれば返す。
[[nodiscard]] std::optional<std::string> load_secret(std::string_view name);
/// 誤りは、画面にそのまま出せる文。
[[nodiscard]] std::expected<void, std::string> store_secret(std::string_view name,
                                                            std::string_view secret);
/// 無くても誤りにしない。
void forget_secret(std::string_view name);

} // namespace velox::platform
