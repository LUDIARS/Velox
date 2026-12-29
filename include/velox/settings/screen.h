// Domain: settings
// 画面のパターン。本文の周りに何を出すかの組み合わせに、名前を付けたもの。
// 増やすときは、ここに名前を、screen.cpp の表に 1 行を、command.cpp に選ぶための操作を足す。
#pragma once
#include "velox/settings/theme.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace velox::settings {

enum class Screen : std::uint8_t { Standard, Classic, Bare };
inline constexpr std::size_t kScreenCount = 3;

struct ScreenView {
    Screen screen;
    std::string_view id;    // 設定ファイルで使う名前
    std::string_view title; // 画面に出す名前
    // 本文の周りの部品
    bool menu = false, tools = false, tabs = false, status = false, scrollbar = false;
    // 本文の中。行番号とルーラーは、設定でも出しているときだけ出る
    bool line_numbers = false, ruler = false;
    bool column_lines = false; // 決めた桁の縦線
    bool current_line = false; // カーソルの行に色を敷く
    bool underline = false;    // カーソルの行に下線を引く
    bool marks = false; // 改行、タブ、全角の空白、ファイルの終わりの記号
    bool fine_ruler = false; // 1 桁ごとの目盛りと、行番号の右の境の線
    const Theme& (*light)() noexcept = light_theme;
    const Theme& (*dark)() noexcept = dark_theme;
};
/// Screen の並びと同じ順。
[[nodiscard]] std::span<const ScreenView> screens() noexcept;
[[nodiscard]] const ScreenView& info(Screen screen) noexcept;
[[nodiscard]] std::optional<Screen> find_screen(std::string_view id) noexcept;

} // namespace velox::settings
