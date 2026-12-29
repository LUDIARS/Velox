// Domain: lsp
// 言語サーバーとのやり取りの書き方。長さを付けた JSON、file: の URI、桁の数え方。
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace velox::lsp {

/// 1 通の上限。これより長いと名乗る相手とは、やり取りを打ち切る。
inline constexpr std::size_t kMostBody = std::size_t{64} << 20;

/// 本文に Content-Length を付ける。
[[nodiscard]] std::string framed(std::string_view body);

/// 届いたバイトを、1 通ずつに切り分ける。
class Frames {
public:
    void add(std::string_view bytes) { waiting_ += bytes; }
    /// そろった次の本文。まだなら nullopt。
    [[nodiscard]] std::optional<std::string> next();
    /// 見出しが読めないか、長すぎるもの。続きはもう読めない。
    [[nodiscard]] bool broken() const noexcept { return broken_; }

private:
    std::string waiting_;
    bool broken_ = false;
};

[[nodiscard]] std::string to_uri(const std::filesystem::path& path);
/// file: でない URI なら nullopt。
[[nodiscard]] std::optional<std::filesystem::path> from_uri(std::string_view uri);

/// 桁の数え方。どちらを使うかは、はじめに相手と決める。
enum class Columns : std::uint8_t { Utf8, Utf16 };
/// line (UTF-8) の中の byte の位置を、相手の数え方にする。
[[nodiscard]] std::size_t to_column(std::string_view line, std::size_t byte, Columns columns);
[[nodiscard]] std::size_t from_column(std::string_view line, std::size_t column, Columns columns);

} // namespace velox::lsp
