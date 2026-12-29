// Domain: foundation
// 改行の探索。AVX2 で数え、見つける。ファイル全体にも表示範囲にも使う。
#pragma once
#include <cstddef>
#include <string_view>

namespace velox::base {

inline constexpr std::size_t kNotFound = std::string_view::npos;

/// '\n' の数。
[[nodiscard]] std::size_t count_newlines(std::string_view bytes) noexcept;
/// 最初の '\n' の位置。無ければ kNotFound。
[[nodiscard]] std::size_t find_newline(std::string_view bytes) noexcept;
/// 最後の '\n' の位置。無ければ kNotFound。
[[nodiscard]] std::size_t find_last_newline(std::string_view bytes) noexcept;
/// n 番目 (0 始まり) の '\n' の位置。無ければ kNotFound。
[[nodiscard]] std::size_t find_nth_newline(std::string_view bytes, std::size_t n) noexcept;

} // namespace velox::base
