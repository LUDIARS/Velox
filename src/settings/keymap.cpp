// Domain: settings
#include "velox/settings/keymap.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace velox::settings {
namespace {

using base::Key;

struct KeyNameView {
    std::string_view name; // 設定ファイルでの書き方。最初に出てくるものを画面にも使う
    std::string_view shown;
    Key key;
};
constexpr std::array kNames{
    KeyNameView{"up", "↑", Key::Up},
    KeyNameView{"down", "↓", Key::Down},
    KeyNameView{"left", "←", Key::Left},
    KeyNameView{"right", "→", Key::Right},
    KeyNameView{"home", "Home", Key::Home},
    KeyNameView{"end", "End", Key::End},
    KeyNameView{"pageup", "PageUp", Key::PageUp},
    KeyNameView{"pagedown", "PageDown", Key::PageDown},
    KeyNameView{"enter", "Enter", Key::Enter},
    KeyNameView{"tab", "Tab", Key::Tab},
    KeyNameView{"backspace", "Backspace", Key::Backspace},
    KeyNameView{"delete", "Delete", Key::Delete},
    KeyNameView{"escape", "Esc", Key::Escape},
    KeyNameView{"insert", "Insert", Key::Insert},
    KeyNameView{"space", "Space", Key::Space},
    KeyNameView{"plus", "+", Key::Plus},
    KeyNameView{"=", "+", Key::Plus},
    KeyNameView{"-", "-", Key::Minus},
    KeyNameView{"minus", "-", Key::Minus},
    KeyNameView{",", ",", Key::Comma},
    KeyNameView{".", ".", Key::Period},
    KeyNameView{"/", "/", Key::Slash},
    KeyNameView{"\\", "\\", Key::Backslash},
    KeyNameView{"[", "[", Key::BracketLeft},
    KeyNameView{"]", "]", Key::BracketRight},
    KeyNameView{"`", "`", Key::Backquote},
    KeyNameView{";", ";", Key::Semicolon},
    KeyNameView{"'", "'", Key::Quote},
};

Key from(Key first, int offset) noexcept {
    return static_cast<Key>(std::to_underlying(first) + offset);
}

std::optional<Key> parse_key(std::string_view name) {
    if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') return from(Key::A, name[0] - 'a');
    if (name.size() == 1 && name[0] >= '0' && name[0] <= '9')
        return from(Key::Digit0, name[0] - '0');
    if (name.size() >= 2 && name.size() <= 3 && name[0] == 'f' &&
        std::ranges::all_of(name.substr(1), [](char c) { return c >= '0' && c <= '9'; })) {
        const int number =
            name.size() == 2 ? name[1] - '0' : (name[1] - '0') * 10 + (name[2] - '0');
        if (number >= 1 && number <= 12) return from(Key::F1, number - 1);
    }
    const auto found = std::ranges::find(kNames, name, &KeyNameView::name);
    return found == kNames.end() ? std::nullopt : std::optional(found->key);
}

std::string shown_key(Key key) {
    if (key >= Key::A && key <= Key::Z)
        return std::string(
            1, static_cast<char>('A' + (std::to_underlying(key) - std::to_underlying(Key::A))));
    if (key >= Key::Digit0 && key <= Key::Digit9)
        return std::string(1, static_cast<char>('0' + (std::to_underlying(key) -
                                                       std::to_underlying(Key::Digit0))));
    if (key >= Key::F1 && key <= Key::F12)
        return "F" + std::to_string(std::to_underlying(key) - std::to_underlying(Key::F1) + 1);
    const auto found = std::ranges::find(kNames, key, &KeyNameView::key);
    return found == kNames.end() ? std::string() : std::string(found->shown);
}

} // namespace

std::optional<Chord> parse_chord(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    Chord chord;
    std::string_view rest = lower;
    for (std::size_t plus = rest.find('+'); plus != std::string_view::npos && plus > 0;
         plus = rest.find('+')) {
        const auto name = rest.substr(0, plus);
        bool& modifier = name == "ctrl"    ? chord.modifiers.control
                         : name == "shift" ? chord.modifiers.shift
                                           : chord.modifiers.alt;
        if ((name != "ctrl" && name != "shift" && name != "alt") || modifier) return std::nullopt;
        modifier = true;
        rest.remove_prefix(plus + 1);
    }
    const auto key = parse_key(rest);
    if (!key) return std::nullopt;
    chord.key = *key;
    return chord;
}

std::string to_string(const Chord& chord) {
    std::string out;
    if (chord.modifiers.control) out += "Ctrl+";
    if (chord.modifiers.alt) out += "Alt+";
    if (chord.modifiers.shift) out += "Shift+";
    return out + shown_key(chord.key);
}

Keymap Keymap::defaults() {
    Keymap map;
    for (const auto& command : commands())
        if (const auto chord = parse_chord(command.keys)) map.assign(*chord, command.command);
    // 同じ操作の 2 つ目の割り当て。
    map.bindings_.push_back({{Key::Z, {.shift = true, .control = true}}, Command::Redo});
    map.bindings_.push_back({{Key::PageDown, {.control = true}}, Command::NextTab});
    map.bindings_.push_back({{Key::PageUp, {.control = true}}, Command::PreviousTab});
    map.bindings_.push_back({{Key::Plus, {.shift = true, .control = true}}, Command::ZoomIn});
    map.bindings_.push_back({{Key::Insert, {.shift = true}}, Command::Paste});
    map.bindings_.push_back({{Key::Insert, {.control = true}}, Command::Copy});
    return map;
}

void Keymap::assign(const Chord& chord, std::optional<Command> command) {
    std::erase_if(bindings_, [&](const Binding& binding) { return binding.chord == chord; });
    if (command) bindings_.push_back({chord, *command});
}

std::optional<Command> Keymap::find(const Chord& chord) const noexcept {
    const auto found = std::ranges::find(bindings_, chord, &Binding::chord);
    return found == bindings_.end() ? std::nullopt : std::optional(found->command);
}

std::optional<Chord> Keymap::chord_for(Command command) const noexcept {
    const auto found = std::ranges::find(bindings_, command, &Binding::command);
    return found == bindings_.end() ? std::nullopt : std::optional(found->chord);
}

} // namespace velox::settings
