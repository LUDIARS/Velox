// Domain: layout
// 表示の行。本文の行を、画面に出す 1 段ずつに区切る。どの処理も見える範囲の近くだけを読む。
#pragma once
#include "velox/text/text.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace velox::layout {

struct Options {
    int columns = 80; // 折り返しに使う桁数
    int tab_width = 4;
    bool wrap = false; // 画面の幅で折り返す
};

/// これより長い行は「巨大な行」として、桁数ぶんのバイトごとの仮想の行に区切る。
/// 折り返しの位置が行の中身によらず決まるので、数十 MB の行の途中へもすぐ飛べる。
inline constexpr std::size_t kLongLine = 16384;

/// 画面の 1 段。
struct Row {
    std::size_t begin = 0;
    std::size_t end = 0;  // 改行を含まない中身の終わり
    std::size_t next = 0; // 次の段の始まり。has_next のときだけ意味がある
    bool has_next = false;
    bool starts_line = true; // 本文の行の最初の段か
    bool ends_line = true;   // 本文の行の最後の段か
    bool operator==(const Row&) const = default;
};

[[nodiscard]] Row row_at(const text::Text& text, std::size_t offset, const Options& options);
[[nodiscard]] std::optional<Row> next_row(const text::Text& text, const Row& row,
                                          const Options& options);
[[nodiscard]] std::optional<Row> previous_row(const text::Text& text, const Row& row,
                                              const Options& options);

/// 段の中の 1 文字。
struct Glyph {
    char32_t value = 0;       // タブは U+0009 のまま渡す
    std::uint32_t offset = 0; // 段の先頭からのバイト数
    std::uint32_t length = 0; // バイト数
    std::int32_t column = 0;  // 段の先頭からの桁
    std::int32_t cells = 0;   // 占める桁数。前の文字に重なる文字は 0
};

/// [first_column, last_column) に見える文字を out に入れる
/// (前の中身は消す)。段全体の桁数は返さない。
void shape(const text::Text& text, const Row& row, const Options& options, int first_column,
           int last_column, std::vector<Glyph>& out);
/// offset の桁。offset は段の中であること。
[[nodiscard]] int column_of(const text::Text& text, const Row& row, std::size_t offset,
                            const Options& options);
/// column (桁の途中も指せる) に最も近い文字の境目。
[[nodiscard]] std::size_t offset_at(const text::Text& text, const Row& row, double column,
                                    const Options& options);

} // namespace velox::layout
