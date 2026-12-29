// Domain: foundation
// UTF-8 の読み書きと、等幅の升目で数える文字の幅。
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace velox::base {

inline constexpr char32_t kReplacement = U'\uFFFD';

struct Decoded {
    char32_t value = kReplacement;
    std::uint32_t length = 1; // 読んだバイト数。不正なバイトは 1 バイトずつ U+FFFD にする
    bool valid = false;
};

/// 先頭の 1 文字を読む。bytes は空でないこと。
[[nodiscard]] Decoded decode_utf8(std::string_view bytes) noexcept;
/// at が文字の途中なら、その文字の先頭まで戻す。
[[nodiscard]] std::size_t floor_boundary(std::string_view bytes, std::size_t at) noexcept;
void append_utf8(std::string& out, char32_t value);
[[nodiscard]] std::u32string to_utf32(std::string_view bytes);
/// 全体が正しい UTF-8 なら npos。そうでなければ最初の不正なバイトの位置。
[[nodiscard]] std::size_t find_invalid_utf8(std::string_view bytes) noexcept;

/// 前の文字に重なる文字 (結合文字、異体字セレクタ、ZWJ など) か。
[[nodiscard]] bool is_extending(char32_t value) noexcept;
/// 升目の数。全角は 2、重なる文字は 0、それ以外は 1。タブと改行は呼び出し側が扱う。
[[nodiscard]] int cell_width(char32_t value) noexcept;
/// 単語の移動で使う文字の種類。
enum class CharClass : std::uint8_t { Space, Word, Punctuation, Han, Hiragana, Katakana };
[[nodiscard]] CharClass classify(char32_t value) noexcept;

} // namespace velox::base
