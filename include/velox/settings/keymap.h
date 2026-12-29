// Domain: settings
// ショートカット。キーの組み合わせから操作を引く。
#pragma once
#include "velox/base/key.h"
#include "velox/settings/command.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::settings {

struct Chord {
    base::Key key = base::Key::None;
    base::Modifiers modifiers;
    bool operator==(const Chord&) const = default;
};
/// "ctrl+shift+p" のような書き方を読む。読めなければ nullopt。
[[nodiscard]] std::optional<Chord> parse_chord(std::string_view text);
/// 画面に出す書き方 ("Ctrl+Shift+P")。
[[nodiscard]] std::string to_string(const Chord& chord);

class Keymap {
public:
    /// 既定の割り当て。
    [[nodiscard]] static Keymap defaults();
    /// chord に割り当てる。前の割り当ては消える。command が nullopt なら割り当てを外すだけ。
    void assign(const Chord& chord, std::optional<Command> command);
    [[nodiscard]] std::optional<Command> find(const Chord& chord) const noexcept;
    [[nodiscard]] std::optional<Chord> chord_for(Command command) const noexcept;

private:
    struct Binding {
        Chord chord;
        Command command;
    };
    std::vector<Binding> bindings_;
};

} // namespace velox::settings
