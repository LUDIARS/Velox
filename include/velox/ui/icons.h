// Domain: ui
// 道具の帯に出す絵。16 x 16 の升目で、色はテーマに合わせる。
#pragma once
#include "velox/settings/theme.h"

#include <tela/drawing.hpp>

#include <cstdint>

namespace velox::ui {

enum class Icon : std::uint8_t {
    NewFile,
    Open,
    Save,
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    Find,
    Previous,
    Next,
    Replace,
    FindInProject,
    Outline,
    Wrap,
    Look,
    Commands,
};
inline constexpr float kIconSide = 16;

/// 左上を (x, y) に置いて描く (論理ピクセル)。
void draw_icon(tela::Drawing& drawing, Icon icon, float x, float y, const settings::Theme& theme);

} // namespace velox::ui
