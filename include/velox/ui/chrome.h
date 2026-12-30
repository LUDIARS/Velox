// Domain: ui
// 本文を囲む部品。上の道具の帯とタブ、下の状態の行、知らせの帯。
#pragma once
#include "velox/scene/scene.h"
#include "velox/ui/icons.h"

#include <tela/document.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace velox::ui {

struct Tab {
    std::string name;
    bool modified = false;
    bool active = false;
};
/// 状態の行の 1 項目。action があれば押せる。
struct StatusItem {
    std::string text;
    std::function<void()> action;
};
enum class Tone : std::uint8_t { Neutral, Good, Warning, Bad };
/// 知らせ。返事の要るものにはボタンが付く。
struct Notice {
    struct Button {
        std::string label;
        std::function<void()> action;
    };
    Tone tone = Tone::Neutral;
    std::string text;
    std::vector<Button> buttons;
};

/// 道具の帯のボタン。
struct Tool {
    Icon icon = Icon::NewFile;
    bool separated = false; // 左に区切りを置く
    bool on = false;        // 今それになっている
    bool hot = false;       // マウスが上にある
    std::function<void()> action;
};

struct Chrome {
    const settings::Theme* theme = nullptr; // tools を出すときは null にしない
    float above = 0;                        // 上に置いた、ほかの部品の高さ
    std::vector<Tool> tools = {};           // 空なら帯を出さない
    bool show_tabs = true, show_status = true;
    std::vector<Tab> tabs;
    std::function<void(std::size_t)> choose_tab, close_tab;
    std::vector<StatusItem> left, right;
    std::optional<Notice> notice;
};

/// 部品を置いた残りの、本文に使える上下の範囲 (論理ピクセル)。
struct Extent {
    float width = 0, height = 0; // ウィンドウ全体
    float cell = 8, line = 20;   // 部品の文字の 1 桁と 1 行
    scene::Color border;         // 本文の上に出る窓の枠
};
struct Margins {
    float top = 0, bottom = 0;
};
Margins declare_chrome(tela::Document& document, const Chrome& chrome, const Extent& extent);

} // namespace velox::ui
