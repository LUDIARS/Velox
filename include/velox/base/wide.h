// Domain: foundation
// UTF-8 と UTF-16 の変換 (Win32 の境界と UTF-16 のファイル)、UTF-8 とパスの変換。
#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace velox::base {

/// 不正なバイトと対になっていないサロゲートは U+FFFD にする。
[[nodiscard]] std::u16string to_utf16(std::string_view utf8);
[[nodiscard]] std::string from_utf16(std::u16string_view utf16);

#ifdef _WIN32
[[nodiscard]] std::wstring widen(std::string_view utf8);
[[nodiscard]] std::string narrow(std::wstring_view wide);
#endif

[[nodiscard]] std::filesystem::path path_from_utf8(std::string_view utf8);
[[nodiscard]] std::string path_to_utf8(const std::filesystem::path& path);

/// 環境変数にあるパス。無いか空なら nullopt。
[[nodiscard]] std::optional<std::filesystem::path> environment_path(const std::string& name);

} // namespace velox::base
