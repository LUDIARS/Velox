// Domain: settings
#include "velox/settings/edit.h"
#include "velox/settings/settings.h"

#include <lapilli/test/check.hpp>

using namespace velox::settings;

LAPILLI_TEST("値だけを書き換え、説明と並びはそのまま残す") {
    const auto out = set_value(
        "# 見出し\n[theme]\nmode = \"system\"   # 説明\n[theme.dark]\n"
        "background = \"#102030\"\n",
        "theme", "mode", "\"dark\"");
    LAPILLI_CHECK(out.has_value());
    LAPILLI_CHECK_EQ(*out, std::string("# 見出し\n[theme]\nmode = \"dark\"   # 説明\n[theme.dark]\n"
                                       "background = \"#102030\"\n"));
}

LAPILLI_TEST("無い項目は表の先頭に、無い表は最後に足す") {
    LAPILLI_CHECK_EQ(set_value("[window]\nother = 1\n", "window", "screen", "\"bare\"").value(),
                     std::string("[window]\nscreen = \"bare\"\nother = 1\n"));
    LAPILLI_CHECK_EQ(
        set_value("[editor]\r\nwrap = true", "window", "screen", "\"bare\"").value(),
        std::string("[editor]\r\nwrap = true\r\n\r\n[window]\r\nscreen = \"bare\"\r\n"));
    LAPILLI_CHECK_EQ(set_value("", "theme", "mode", "\"dark\"").value(),
                     std::string("[theme]\nmode = \"dark\"\n"));
    // [theme.dark] しか無くても、[theme] を後から足せる
    const auto child =
        set_value("[theme.dark]\nbackground = \"#102030\"\n", "theme", "mode", "\"dark\"");
    LAPILLI_CHECK(child && parse(*child).settings.appearance == Appearance::Dark);
}

LAPILLI_TEST("文字列の中の似た行は書き換えず、直せない書き方は断る") {
    const std::string tricky = "[a]\ntext = \"\"\"\n[theme]\nmode = 1\n\"\"\"\n";
    const auto out = set_value(tricky, "theme", "mode", "\"dark\"");
    LAPILLI_CHECK(!out && out.error() == EditError::Unsupported);
    const auto dotted = set_value("theme.mode = \"light\"\n", "theme", "mode", "\"dark\"");
    LAPILLI_CHECK(!dotted && dotted.error() == EditError::Unsupported);
    const auto broken = set_value("[theme\n", "theme", "mode", "\"dark\"");
    LAPILLI_CHECK(!broken && broken.error() == EditError::Unreadable);
}

LAPILLI_TEST("既定の設定ファイルに、選んだ画面とテーマを残して読み戻せる") {
    std::string file(default_file());
    for (const auto& view : screens()) {
        file = set_value(file, "window", "screen", "\"" + std::string(view.id) + "\"").value();
        file = set_value(file, "theme", "mode", "\"light\"").value();
        const auto loaded = parse(file);
        LAPILLI_CHECK(loaded.problems.empty());
        LAPILLI_CHECK(loaded.settings.screen == view.screen);
        LAPILLI_CHECK(loaded.settings.theme(true) == view.light());
    }
}

LAPILLI_TEST("書いた色はどの画面にも使い、知らない画面の名前は説明が付く") {
    const auto loaded = parse(
        "[window]\nscreen = \"wide\"\n[theme.dark]\ncaret = \"#010203\"\n"
        "match = \"red\"\n");
    LAPILLI_CHECK(loaded.settings.screen == Screen::Standard);
    LAPILLI_CHECK_EQ(loaded.problems.size(), std::size_t{2});
    for (const auto& pair : loaded.settings.colors)
        LAPILLI_CHECK((pair.dark.caret == velox::scene::Color{1, 2, 3}));
}
