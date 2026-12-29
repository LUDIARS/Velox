// Domain: session
// カーソルの移動。画面の行 (折り返した段) に沿った上下と、行頭、行末、ページを扱う。
#pragma once
#include "velox/session/file_session.h"

#include <cstdint>

namespace velox::session {

enum class Motion : std::uint8_t {
    Left,
    Right,
    WordLeft,
    WordRight,
    Up,
    Down,
    PageUp,
    PageDown,
    LineStart,
    LineEnd,
    TextStart,
    TextEnd,
};

/// 上下の移動で保つ桁。上下以外で動いたら忘れる。
class Cursor {
public:
    /// カーソルを動かし、見えるようにする。extend なら選択を伸ばす。
    void move(FileSession& file, Motion motion, bool extend);
    /// 編集や、ほかの方法でカーソルを動かした後に呼ぶ。
    void forget_column() noexcept { column_ = -1; }

private:
    [[nodiscard]] std::size_t vertical(FileSession& file, std::size_t from, int rows);
    int column_ = -1;
};

} // namespace velox::session
