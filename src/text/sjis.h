// Domain: text-buffer
// CP932 (Shift_JIS) の 1 区切りの変換。OS の変換表を使う。
#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace velox::text::detail {

/// 読めないバイトは U+FFFD にする。
void decode_sjis(std::string_view bytes, std::string& out);
/// 変換先に無い文字があれば nullopt。
[[nodiscard]] std::optional<std::string> encode_sjis(std::string_view utf8);

} // namespace velox::text::detail
