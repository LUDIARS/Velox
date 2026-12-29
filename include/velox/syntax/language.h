// Domain: syntax
// 言語ごとの色付けの決まり。はじめから知っている言語の表。
#pragma once
#include "velox/syntax/lexer.h"

#include <string_view>

namespace velox::syntax {

/// name は設定での言語の名前 ("C++" など)。知らない言語なら、色を付けない決まり。
[[nodiscard]] LexerRules known_rules(std::string_view name);

} // namespace velox::syntax
