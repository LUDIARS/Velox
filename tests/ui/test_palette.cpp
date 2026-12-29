// Domain: ui
#include "velox/base/fuzzy.h"
#include "velox/ui/chrome.h"
#include "velox/ui/palette.h"
#include "velox/ui/panel.h"

#include <lapilli/test/check.hpp>

using namespace velox;
using base::Key;
using ui::Palette;
using ui::Panel;

namespace {

const ui::Look kLook{.theme = &settings::dark_theme(), .font = {}, .font_size = 13, .scale = 2};
const ui::Extent kExtent{.width = 800, .height = 450, .cell = 7.8F, .line = 20, .border = {}};

} // namespace

LAPILLI_TEST("候補は、含むもの、とびとびに合うものの順に並ぶ") {
    LAPILLI_CHECK(!base::match_score("xyz", "file.open"));
    LAPILLI_CHECK(base::match_score("open", "file.open") > base::match_score("fopn", "file.open"));
    LAPILLI_CHECK(base::match_score("SAVE", "file.save").has_value());
    LAPILLI_CHECK(base::match_score("保存", "名前を付けて保存").has_value());
}

LAPILLI_TEST("打って絞り、キーで選ぶと、選んだ候補の番号が届く") {
    Panel panel;
    Palette palette;
    panel.arrange(1600, 900, kLook);
    std::optional<std::size_t> chosen;
    std::string text;
    const auto declare = [&](std::string_view preedit = {}, std::size_t at = 0) {
        tela::Document document;
        palette.declare(document, kExtent, preedit, at);
        panel.declare(std::move(document));
        if (palette.is_open()) panel.focus(std::string(Palette::kField));
    };
    palette.open({.placeholder = "操作",
                  .choices = {{"開く", "", "file.open"},
                              {"保存", "", "file.save"},
                              {"名前を付けて保存", "", "file.save_as"}},
                  .done =
                      [&](std::optional<std::size_t> choice, const std::string& query) {
                          chosen = choice;
                          text = query;
                      },
                  .changed = {}});
    declare();
    LAPILLI_CHECK(panel.has_focus() && panel.text("sa"));
    declare();
    LAPILLI_CHECK(panel.text("ve"));
    LAPILLI_CHECK_EQ(palette.query(), std::string("save"));
    declare("へんかん", panel.field_caret());
    LAPILLI_CHECK(palette.query() == "save" && panel.bounds(Palette::kField).width > 0);
    declare();
    LAPILLI_CHECK(palette.key(Key::Down) && palette.key(Key::Enter));
    LAPILLI_CHECK(chosen == std::size_t{2} && text == "save" && !palette.is_open());
    declare();
    LAPILLI_CHECK(!panel.has_focus() && panel.bounds(Palette::kField).width == 0);
}

LAPILLI_TEST("タブは押すと選ばれ、部品の無い所の操作は本文へ渡る") {
    Panel panel;
    panel.arrange(1600, 900, kLook);
    std::size_t tab = 9;
    ui::Chrome chrome{.tabs = {{"a.cpp", false, true}, {"b.cpp", true, false}},
                      .choose_tab = [&](std::size_t i) { tab = i; },
                      .close_tab = [&](std::size_t i) { tab = 100 + i; },
                      .left = {{"path", {}}},
                      .right = {{"UTF-8", {}}},
                      .notice = std::nullopt};
    tela::Document document;
    const auto margins = ui::declare_chrome(document, chrome, kExtent);
    panel.declare(std::move(document));
    const auto press = [&](std::string_view id) {
        const auto rect = panel.bounds(id);
        const float x = rect.x + 4;
        const float y = rect.y + rect.height / 2;
        return panel.pointer(Panel::Pointer::Down, x, y) && panel.pointer(Panel::Pointer::Up, x, y);
    };
    LAPILLI_CHECK(press("tab.1") && tab == 1);
    LAPILLI_CHECK(press("tab.0.close") && tab == 100);
    LAPILLI_CHECK(!panel.pointer(Panel::Pointer::Down, 800, (margins.top + 20) * 2));
    scene::Scene scene;
    scene.reset(1600, 900, {});
    panel.draw(scene);
    LAPILLI_CHECK(scene.items().size() > 10);
}

LAPILLI_TEST("外で絞る候補は、渡した順のまま出す") {
    Palette palette;
    std::vector<std::string> asked;
    std::optional<std::size_t> chosen;
    palette.open(
        {.placeholder = "",
         .choices = {},
         .done = [&](std::optional<std::size_t> choice, const std::string&) { chosen = choice; },
         .changed = [&](const std::string& query) { asked.push_back(query); },
         .filtered = true});
    palette.set_query("ab");
    LAPILLI_CHECK_EQ(asked.back(), std::string("ab"));
    LAPILLI_CHECK(palette.key(Key::Enter) && palette.is_open()); // 候補が届くまで選べない
    palette.show({{"zz", "", ""}, {"ab", "", ""}});
    LAPILLI_CHECK(palette.key(Key::Enter) && !palette.is_open());
    LAPILLI_CHECK(chosen == std::size_t{0});
}
