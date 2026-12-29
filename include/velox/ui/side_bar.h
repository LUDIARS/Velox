// Domain: ui
// 右側の会話の欄。上に題とボタン、下に入力欄を置き、間は本文と同じ描き方で会話を描く。
#pragma once
#include "velox/ui/chrome.h"

#include <tela/document.hpp>

#include <functional>
#include <string>
#include <string_view>

namespace velox::ui {

struct SideBar {
    static constexpr std::string_view kInput = "side.input";

    std::string input;
    std::string note; // 一緒に送るもの、または今していること
    bool busy = false;
    std::function<void(const std::string&)> on_input;
    std::function<void()> send, stop, restart, close, drop_note;
};

/// 幅 width の欄を右端に置く。top と bottom
/// は、ほかの部品が使った高さ。返すのは、この欄の中で部品が使った 上下の高さ (論理ピクセル)。
Margins declare_side_bar(tela::Document& document, const SideBar& bar, const Extent& extent,
                         float width, const Margins& outside);

} // namespace velox::ui
