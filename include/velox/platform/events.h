// Domain: platform
// ウィンドウから届く出来事。OS の違いはここまでで吸収する。
#pragma once
#include "velox/base/clock.h"
#include "velox/base/key.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace velox::platform {

using base::Key;
using base::Modifiers;

struct KeyPress {
    Key key = Key::None;
    Modifiers modifiers;
    bool repeated = false;
};
struct KeyRelease {
    Key key = Key::None;
};
/// 確定した文字。
struct TextInput {
    std::string utf8;
};
/// IME の変換中の文字。空なら変換が終わったか取り消された。
struct Composition {
    struct Clause {
        std::size_t begin = 0, end = 0; // text の中のバイト位置
        bool selected = false;          // 変換の対象になっている文節
    };
    std::string text;
    std::size_t caret = 0;
    std::vector<Clause> clauses;
};
struct PointerMove {
    float x = 0, y = 0;
    Modifiers modifiers;
};
enum class Button : std::uint8_t { Left, Middle, Right };
struct PointerButton {
    Button button = Button::Left;
    bool pressed = false;
    int clicks = 1; // 2 ならダブルクリック
    float x = 0, y = 0;
    Modifiers modifiers;
};
struct Wheel {
    float x = 0, y = 0; // 1 目盛りが 1。y は上 (本文の先頭の方) が正
    Modifiers modifiers;
};
/// 描く範囲か、表示の倍率が変わった。
struct Resize {};
struct FocusChange {
    bool focused = false;
};
/// OS のライト/ダークの設定が変わった。
struct ThemeChange {};
struct FileDrop {
    std::vector<std::filesystem::path> paths;
};
struct CloseRequest {};
/// 別のスレッドから Window::wake で起こされた。
struct Wake {};

struct Event {
    std::variant<Wake, KeyPress, KeyRelease, TextInput, Composition, PointerMove, PointerButton,
                 Wheel, Resize, FocusChange, ThemeChange, FileDrop, CloseRequest>
        what;
    base::Time at = base::Clock::now(); // 受け付けた時刻。Present までの時間を測る起点
};

} // namespace velox::platform
