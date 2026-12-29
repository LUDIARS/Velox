// Domain: text-buffer
// 文字コード。編集はすべて UTF-8 で行い、ほかの文字コードは開くときと保存するときに変換する。
#pragma once
#include "velox/base/jobs.h"
#include "velox/text/text.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace velox::text {

enum class Encoding : std::uint8_t { Utf8, Utf8Bom, ShiftJis, Utf16Le, Utf16Be };
[[nodiscard]] std::string_view to_string(Encoding encoding) noexcept;

enum class LineEnding : std::uint8_t { Lf, CrLf };
[[nodiscard]] std::string_view to_string(LineEnding ending) noexcept;

enum class EncodingError : std::uint8_t { Unrepresentable, Cancelled };
[[nodiscard]] std::string_view to_string(EncodingError error) noexcept;

/// 先頭 64 KiB から判定する。UTF-8 として読めれば UTF-8 とみなす。
[[nodiscard]] Encoding detect_encoding(std::string_view bytes) noexcept;
/// 先頭 64 KiB で最初に出てくる改行の種類。改行が無ければ、この OS の既定。
[[nodiscard]] LineEnding detect_line_ending(std::string_view bytes) noexcept;
/// 編集用の UTF-8 と同じ並びか。true ならファイルをそのまま使える。
[[nodiscard]] constexpr bool is_utf8(Encoding encoding) noexcept {
    return encoding == Encoding::Utf8 || encoding == Encoding::Utf8Bom;
}

/// UTF-8 へ変換する。読めない所は U+FFFD にする。UTF-16 の BOM は取り除く。
[[nodiscard]] std::string decode(std::string_view bytes, Encoding encoding);
/// 大きなファイルを、行の区切りで分けて並列に変換する。打ち切られたら Cancelled。
[[nodiscard]] std::expected<std::string, EncodingError> decode_parallel(
    std::string_view bytes, Encoding encoding, base::JobPool& pool, const base::CancelFlag& cancel);
/// limit バイト前後の、変換の切れ目になる位置。
[[nodiscard]] std::size_t safe_cut(std::string_view bytes, Encoding encoding,
                                   std::size_t limit) noexcept;
/// UTF-8 から変換する。変換先に無い文字があれば Unrepresentable。UTF-16 には BOM を付ける。
[[nodiscard]] std::expected<std::string, EncodingError> encode(std::string_view utf8,
                                                               Encoding encoding);

} // namespace velox::text
