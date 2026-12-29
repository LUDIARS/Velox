// Domain: ui
// ファイル内の検索と置換の帯。上のタブのすぐ下に出る。
#pragma once
#include "velox/ui/chrome.h"

#include <tela/document.hpp>

#include <functional>
#include <string>
#include <string_view>

namespace velox::ui {

struct FindBar {
    static constexpr std::string_view kQuery = "find.query";
    static constexpr std::string_view kReplacement = "find.replacement";

    std::string query, replacement;
    std::string status; // 件数、または式の誤り
    bool failed = false;
    bool replacing = false;
    bool match_case = false, whole_word = false, regex = false;
    std::function<void(const std::string&)> on_query, on_replacement;
    std::function<void()> toggle_case, toggle_word, toggle_regex;
    std::function<void()> previous, next, replace_one, replace_all, suggest, close;
};

/// y から下に置き、使った高さを返す (論理ピクセル)。
float declare_find_bar(tela::Document& document, const FindBar& bar, const Extent& extent, float y);

} // namespace velox::ui
