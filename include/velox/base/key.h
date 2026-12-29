// Domain: foundation
// キーの名前。OS の違いを吸収した後の、ショートカットに使うキーだけを並べる。
#pragma once
#include <cstdint>

namespace velox::base {

enum class Key : std::uint8_t {
    None,
    Up,
    Down,
    Left,
    Right,
    Home,
    End,
    PageUp,
    PageDown,
    Enter,
    Tab,
    Backspace,
    Delete,
    Escape,
    Insert,
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    Digit0,
    Digit1,
    Digit2,
    Digit3,
    Digit4,
    Digit5,
    Digit6,
    Digit7,
    Digit8,
    Digit9,
    Plus,
    Minus,
    Comma,
    Period,
    Slash,
    Backslash,
    BracketLeft,
    BracketRight,
    Backquote,
    Semicolon,
    Quote,
    Space,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
};

struct Modifiers {
    bool shift = false;
    bool control = false; // macOS では Command
    bool alt = false;
    bool operator==(const Modifiers&) const = default;
};

} // namespace velox::base
