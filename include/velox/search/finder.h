// Domain: search
// 本文の 1 つの版の全体を、行の切れ目で分けて並列に探す。
#pragma once
#include "velox/base/jobs.h"
#include "velox/editor/document.h"
#include "velox/search/pattern.h"
#include "velox/text/text.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace velox::search {

struct Found {
    std::vector<Match> matches; // 位置の順。重ならない
    bool truncated = false;     // 多すぎて途中でやめた
    bool cancelled = false;
};
inline constexpr std::size_t kMaxMatches = 1'000'000;

[[nodiscard]] Found find_all(const text::Text& text, const Pattern& pattern, base::JobPool& pool,
                             const base::CancelFlag& cancel, std::size_t limit = kMaxMatches);
/// [begin, end) を含む行だけを探す。画面に見えている範囲をすぐに強調するのに使う。
[[nodiscard]] std::vector<Match> find_lines(const text::Text& text, const Pattern& pattern,
                                            std::size_t begin, std::size_t end);

/// at 以降の最初の一致の番号 (無ければ先頭に戻る)。forward が false なら、at より前の最後の一致。
[[nodiscard]] std::size_t nearest(std::span<const Match> matches, std::size_t at,
                                  bool forward) noexcept;

/// すべての一致を置き換えた、1 回分の編集。
struct Rewrite {
    editor::Change change; // begin と old_end だけを使う
    std::string replacement;
    std::size_t count = 0;
};
[[nodiscard]] Rewrite replace_all(const text::Text& text, const Pattern& pattern,
                                  std::span<const Match> matches, std::string_view replacement);

} // namespace velox::search
