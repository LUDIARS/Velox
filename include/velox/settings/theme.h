// Domain: settings
// 画面の色。ライトとダークの 2 組を持つ。
#pragma once
#include "velox/scene/scene.h"
#include "velox/syntax/token.h"

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace velox::settings {

struct Theme {
    scene::Color background, foreground;
    scene::Color muted;         // 行番号や説明の文字
    scene::Color current_line;  // カーソルのある行の背景
    scene::Color active_number; // カーソルのある行の番号
    scene::Color selection, caret;
    scene::Color match, current_match; // 検索の一致と、選んでいる一致
    scene::Color ruler;                // 桁の縦線
    scene::Color scrollbar;
    scene::Color composition;                // 変換中の文字の下線
    scene::Color panel, panel_border, field; // タブ、状態の行、コマンドの一覧
    scene::Color accent, good, warning, bad;
    // コードの色
    scene::Color comment, keyword, type, function, string, number, constant, preprocessor;
    scene::Color property, name_space;
    bool operator==(const Theme&) const = default;
};

[[nodiscard]] const Theme& light_theme() noexcept;
[[nodiscard]] const Theme& dark_theme() noexcept;
/// 昔ながらの画面に合わせた、色の少ない組。
[[nodiscard]] const Theme& classic_light_theme() noexcept;
[[nodiscard]] const Theme& classic_dark_theme() noexcept;

/// 役割の色。
[[nodiscard]] scene::Color color_of(const Theme& theme, syntax::Role role) noexcept;

/// 設定ファイルでの色の名前と、その置き場所。
struct ThemeEntryView {
    std::string_view name;
    scene::Color Theme::*color;
};
[[nodiscard]] std::span<const ThemeEntryView> theme_entries() noexcept;

enum class ColorError : std::uint8_t { NotHex };
[[nodiscard]] std::string_view to_string(ColorError error) noexcept;
/// "#RRGGBB" か "#RRGGBBAA"。
[[nodiscard]] std::expected<scene::Color, ColorError> parse_color(std::string_view text) noexcept;

} // namespace velox::settings
