// Domain: foundation
// 打った文字と候補の近さ。操作の一覧、ファイル名、記号の検索で使う。
#pragma once
#include <optional>
#include <string_view>

namespace velox::base {

/// query の文字が candidate に順に出てくれば、近さの点数。大きいほど近い。
/// 大文字と小文字は区別しない。
[[nodiscard]] std::optional<int> match_score(std::string_view query, std::string_view candidate);

} // namespace velox::base
