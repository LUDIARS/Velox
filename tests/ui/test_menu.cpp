// Domain: ui
#include "velox/ui/menu.h"
#include "velox/ui/panel.h"

#include <lapilli/test/check.hpp>

using namespace velox;
using base::Key;
using ui::Menu;

namespace {

constexpr ui::Extent kExtent{.width = 800, .height = 450, .cell = 7.8F, .line = 20, .border = {}};

struct Fixture {
    Menu menu;
    ui::Panel panel;
    std::string done;

    Fixture() {
        panel.arrange(800, 450, {.theme = &settings::dark_theme(), .font = {}});
        menu.set_headings({{"ファイル(F)", Key::F}, {"編集(E)", Key::E}}, [this](std::size_t i) {
            return i == 0 ? items({"新規", "開く"}) : items({"戻す"});
        });
    }
    std::vector<ui::MenuItem> items(const std::vector<std::string>& labels) {
        std::vector<ui::MenuItem> out;
        for (const auto& label : labels)
            out.push_back({.label = label,
                           .detail = {},
                           .action = [this, label] { done = label; },
                           .separated = !out.empty()});
        return out;
    }
    void declare() {
        tela::Document document;
        menu.declare_headings(document, kExtent);
        menu.declare(document, kExtent);
        panel.declare(std::move(document));
    }
    void click(std::string_view id) {
        const auto box = panel.bounds(id);
        const float x = box.x + box.width / 2;
        const float y = box.y + box.height / 2;
        panel.pointer(ui::Panel::Pointer::Down, x, y);
        panel.pointer(ui::Panel::Pointer::Up, x, y);
        declare();
    }
};

} // namespace

LAPILLI_TEST("キーで開いた見出しを左右に移り、上下で選ぶ") {
    Fixture f;
    f.declare();
    LAPILLI_CHECK(!f.menu.key(Key::Down)); // 閉じている間は使わない
    LAPILLI_CHECK(f.menu.heading_of(Key::E) == std::size_t{1} && !f.menu.heading_of(Key::Z));
    f.menu.open(0);
    f.menu.key(Key::Down);
    f.menu.key(Key::Down);
    f.menu.key(Key::Enter);
    LAPILLI_CHECK_EQ(f.done, std::string("開く"));
    LAPILLI_CHECK(!f.menu.is_open());
    f.menu.open(0);
    f.menu.key(Key::Left); // 端からは反対の端へ回る
    f.menu.key(Key::Enter);
    LAPILLI_CHECK_EQ(f.done, std::string("戻す"));
    f.menu.open(1);
    f.menu.key(Key::Escape);
    LAPILLI_CHECK(!f.menu.is_open());
}

LAPILLI_TEST("見出しを押して開き、隣の見出しに来ると開き替わり、項目を押すと実行する") {
    Fixture f;
    f.declare();
    f.click("menu.heading.1");
    LAPILLI_CHECK(f.menu.is_open());
    const auto first = f.panel.bounds("menu.heading.0");
    LAPILLI_CHECK(f.menu.hover(first.x + 5, first.y + 5));
    LAPILLI_CHECK(!f.menu.hover(first.x + 5, first.y + 5));
    f.declare();
    const auto item = f.panel.bounds("menu.item.1");
    LAPILLI_CHECK(f.menu.contains(item.x + 5, item.y + 5) && !f.menu.contains(700, 400));
    f.click("menu.item.1");
    LAPILLI_CHECK_EQ(f.done, std::string("開く"));
}

LAPILLI_TEST("右クリックのメニューは、ウィンドウの中に収める") {
    Fixture f;
    f.menu.open_at(f.items({"切り取り", "コピー", "貼り付け"}), 795, 445);
    f.declare();
    const auto last = f.panel.bounds("menu.item.2");
    LAPILLI_CHECK(last.width > 0 && last.x + last.width <= 800 && last.y + last.height <= 450);
    f.menu.key(Key::Right); // 見出しから開いたものではないので、移る先が無い
    LAPILLI_CHECK(f.menu.is_open());
}
