// Domain: settings
// 画面で選んだことを、設定ファイルに書き足す。利用者が書いた説明や並びには触らない。
#pragma once
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace velox::settings {

enum class EditError : std::uint8_t {
    Unreadable, // もとの設定が TOML として読めない
    Unsupported // 1 行だけの書き換えでは直せない書き方
};
[[nodiscard]] std::string_view to_string(EditError error) noexcept;

/// source の [table] の key を value (TOML での書き方のまま) にしたもの。無ければ足す。
/// ほかの設定が 1 つでも変わってしまうなら、書き換えずに誤りを返す。
[[nodiscard]] std::expected<std::string, EditError> set_value(std::string_view source,
                                                              std::string_view table,
                                                              std::string_view key,
                                                              std::string_view value);

} // namespace velox::settings
