// Domain: markdown
// Markdown を、いちばん外側のまとまりごとの HTML にする。生の HTML は文字として出す。
#pragma once
#include "velox/syntax/lexer.h"

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace velox::markdown {

/// いちばん外側のまとまり (段落、見出し、表など) 1 つ。
struct Block {
    std::size_t begin = 0; // 元の本文での、最初の文字の位置
    std::string html;
    bool operator==(const Block&) const = default;
};
/// コードの言語の名前 (``` の後ろに書くもの) から、色付けの決まりを引く。知らなければ null。
using RulesFor = std::function<const syntax::LexerRules*(std::string_view language)>;

/// CommonMark と、表、タスクリスト、打ち消し線、裸の URL。
/// 危ない行き先 (javascript: など) へのリンクは外す。
[[nodiscard]] std::vector<Block> render(std::string_view source, const RulesFor& rules);

/// 前の並びの [at, at + removed) を、後の並びの [at, at + added) に替える。html だけを比べる。
struct Patch {
    std::size_t at = 0, removed = 0, added = 0;
};
[[nodiscard]] Patch difference(std::span<const Block> before, std::span<const Block> after);

} // namespace velox::markdown
