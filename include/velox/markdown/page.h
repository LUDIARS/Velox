// Domain: markdown
// プレビューのページ。まとまりの並びを見せ、エディタとの間で差し替えとスクロールの知らせをやり取りする。
#pragma once
#include "velox/markdown/markdown.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace velox::markdown {

/// CSS の変数の名前 (background や keyword など) と色 ("#rrggbb")。
using Colors = std::vector<std::pair<std::string, std::string>>;

/// 空のページ。base は、画像などの相対の行き先の元になる URL。/ で終わる。
/// 中のスクリプトだけが動くように、ほかのスクリプトは止めてある。
[[nodiscard]] std::string live_page(std::string_view title, const Colors& colors,
                                    std::string_view base);
/// blocks の入ったページ。スクリプトは入れない。
[[nodiscard]] std::string still_page(std::string_view title, const Colors& colors,
                                     std::string_view base, std::span<const Block> blocks);

// ページへ送る知らせ (JSON)。
/// blocks への差し替え。lines は、それぞれのまとまりの始まりの行 (0 始まり)。
[[nodiscard]] std::string patch_message(const Patch& patch, std::span<const Block> blocks,
                                        std::span<const std::size_t> lines);
[[nodiscard]] std::string scroll_message(double line);
[[nodiscard]] std::string look_message(const Colors& colors, std::string_view base);

/// ページから届く知らせ。
struct PageEvent {
    std::optional<double> line; // この行が上端に来た
    std::string open;           // このリンクが押された。書いてあるままの行き先
};
[[nodiscard]] PageEvent parse_event(std::string_view json);

} // namespace velox::markdown
