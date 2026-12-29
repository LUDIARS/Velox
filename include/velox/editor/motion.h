// Domain: editing
// 本文の中の移動。文字、単語、行の境目を求める。どれも移動先の近くだけを読む。
#pragma once
#include "velox/editor/document.h"
#include "velox/text/text.h"

#include <cstddef>

namespace velox::editor {

/// 見た目の 1 文字 (結合文字、絵文字の連なり、CRLF をまとめたもの) だけ進む、戻る。
[[nodiscard]] std::size_t next_character(const text::Text& text, std::size_t at);
[[nodiscard]] std::size_t previous_character(const text::Text& text, std::size_t at);
/// 単語の終わりへ進む、単語の始まりへ戻る。
[[nodiscard]] std::size_t next_word(const text::Text& text, std::size_t at);
[[nodiscard]] std::size_t previous_word(const text::Text& text, std::size_t at);
/// at を含む単語。
[[nodiscard]] Selection word_at(const text::Text& text, std::size_t at);
/// 行の中身の終わり (改行の前)。CRLF なら CR の前。
[[nodiscard]] std::size_t line_content_end(const text::Text& text, std::size_t at);
/// 行の最初の空白でない文字の位置。
[[nodiscard]] std::size_t first_non_blank(const text::Text& text, std::size_t line_begin);
/// at が文字の途中なら、その先頭へ直す。
[[nodiscard]] std::size_t snap_to_character(const text::Text& text, std::size_t at);

} // namespace velox::editor
