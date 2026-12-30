// Domain: settings
#include "velox/settings/settings.h"

#include <lapilli/test/check.hpp>

using namespace velox::settings;
using velox::base::Key;

LAPILLI_TEST("ショートカットの書き方を読み、画面用に書き戻す") {
    const auto chord = parse_chord("Ctrl+Shift+P");
    LAPILLI_CHECK(chord && chord->key == Key::P && chord->modifiers.control &&
                  chord->modifiers.shift && !chord->modifiers.alt);
    LAPILLI_CHECK_EQ(to_string(*chord), std::string("Ctrl+Shift+P"));
    LAPILLI_CHECK(parse_chord("f12")->key == Key::F12);
    LAPILLI_CHECK(parse_chord("ctrl+plus")->key == Key::Plus);
    LAPILLI_CHECK(parse_chord("ctrl+-")->key == Key::Minus);
    LAPILLI_CHECK(!parse_chord("ctrl+") && !parse_chord("f13") && !parse_chord("hyper+a") &&
                  !parse_chord("ctrl+ctrl+a") && !parse_chord(""));
}

LAPILLI_TEST("既定のショートカットはどれも読めて、重ならない") {
    const auto keys = Keymap::defaults();
    for (const auto& command : commands()) {
        LAPILLI_CHECK(find_command(command.id) == command.command);
        if (command.keys.empty()) continue;
        const auto chord = parse_chord(command.keys);
        LAPILLI_CHECK(chord.has_value());
        LAPILLI_CHECK(keys.find(*chord) == command.command);
    }
}

LAPILLI_TEST("書いた所だけが変わり、使えない所は既定のまま説明が付く") {
    const auto loaded = parse(R"(
[editor]
font = "Test Mono"
font_size = 500
rulers = [72]
wrap = "yes"
[theme]
mode = "dark"
[theme.dark]
background = "#102030"
caret = "red"
[[language]]
name = "C++"
tab_width = 2
[[language]]
name = "Ini"
extensions = [".INI"]
insert_spaces = false
[keys]
"ctrl+s" = ""
"ctrl+k" = "edit.delete_line"
"ctrl+j" = "no.such"
)");
    const auto& settings = loaded.settings;
    LAPILLI_CHECK_EQ(loaded.problems.size(), std::size_t{4});
    LAPILLI_CHECK(settings.fonts == std::vector<std::string>{"Test Mono"});
    LAPILLI_CHECK(settings.font_size == defaults().font_size &&
                  settings.rulers == std::vector<int>{72} && !settings.wrap);
    LAPILLI_CHECK(&settings.theme(false) == &settings.colors[0].dark);
    LAPILLI_CHECK(settings.colors[0].dark.background == (velox::scene::Color{0x10, 0x20, 0x30}));
    LAPILLI_CHECK(settings.colors[0].dark.caret == dark_theme().caret);
    LAPILLI_CHECK_EQ(settings.language_for("a/b/main.CPP").tab_width, 2);
    LAPILLI_CHECK_EQ(settings.language_for("CMakeLists.txt").name, std::string("CMake"));
    LAPILLI_CHECK(settings.language_for("x.ini").name == "Ini" &&
                  !settings.language_for("x.ini").insert_spaces);
    LAPILLI_CHECK_EQ(settings.language_for("readme").tab_width, 4);
    LAPILLI_CHECK(settings.language_for("a.cpp").server == std::vector<std::string>{"clangd"});
    LAPILLI_CHECK(settings.language_for("a.py").server.empty());
    LAPILLI_CHECK(!settings.keys.find({Key::S, {.control = true}}));
    LAPILLI_CHECK(settings.keys.find({Key::K, {.control = true}}) == Command::DeleteLine);
}

LAPILLI_TEST("読めない TOML では既定値を使い、行番号を伝える") {
    const auto loaded = parse("[editor]\nfont_size = \n");
    LAPILLI_CHECK_EQ(loaded.problems.size(), std::size_t{1});
    LAPILLI_CHECK(loaded.problems.front().starts_with("2 行目"));
    LAPILLI_CHECK(parse(default_file()).problems.empty());
    // でたらめな入力で見つけた、前の toml++ が落ちることのあった形。
    LAPILLI_CHECK(!parse("DD\u00F9").problems.empty());
    LAPILLI_CHECK(!parse("[\x04[\x04").problems.empty());
}

LAPILLI_TEST("言語の色付けの決まりを足し、一部だけ替えられる") {
    const auto loaded = parse(R"(
[[language]]
name = "Lua"
extensions = ["lua"]
line_comments = ["--"]
block_comments = [["--[[", "]]"]]
keywords = ["local", "end"]
[[language]]
name = "C++"
types = ["vec3"]
[[language]]
name = "壊れた言語"
block_comments = ["/*"]
[theme.dark]
keyword = "#010203"
)");
    LAPILLI_CHECK_EQ(loaded.problems.size(), std::size_t{1});
    const auto& lua = loaded.settings.language_for("a.lua").rules;
    LAPILLI_CHECK_EQ(lua.keywords.front(), std::string("end"));
    LAPILLI_CHECK_EQ(lua.block_comments.front().second, std::string("]]"));
    const auto& cpp = loaded.settings.language_for("a.cpp").rules;
    LAPILLI_CHECK_EQ(cpp.types.size(), std::size_t{1});
    LAPILLI_CHECK(cpp.preprocessor);
    LAPILLI_CHECK((loaded.settings.colors[0].dark.keyword == velox::scene::Color{1, 2, 3}));
}
