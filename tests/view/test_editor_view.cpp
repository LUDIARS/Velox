// Domain: view
#include "velox/view/editor_view.h"

#include <lapilli/test/check.hpp>

#include <algorithm>

using namespace velox;
using editor::Selection;

namespace {

struct Fixture {
    base::Mailbox mailbox;
    base::JobPool pool{1};
    std::shared_ptr<session::FileSession> file = session::FileSession::untitled({pool, mailbox}, 1);
    view::Style style{.theme = &settings::light_theme(),
                      .metrics = {.cell = 10, .line = 20, .baseline = 15, .size = 14, .scale = 1},
                      .rulers = {80}};
    view::EditorView view;
    scene::Scene scene;
    view::Decoration decoration;

    explicit Fixture(std::string_view text) {
        file->document().edit(0, 0, text);
        file->document().adopt_counts();
        file->document().select(Selection::caret(0));
    }
    void draw(const view::Preedit& preedit = {}) {
        scene.reset(1000, 400, {});
        view.arrange({0, 0, 1000, 400}, style, *file);
        view.draw(scene, style, *file, preedit, decoration, true);
    }
    /// 本文の範囲にある文字を、置いた順に並べる。
    [[nodiscard]] std::u32string shown() const {
        std::u32string out;
        for (const auto& item : scene.items())
            if (item.kind == scene::Item::Kind::Glyph && item.rect.x >= view.text_area().x &&
                item.rect.y >= view.text_area().y)
                out += item.codepoint;
        return out;
    }
};

} // namespace

LAPILLI_TEST("画面の位置と本文の位置が行き来する") {
    Fixture fixture("abc\n漢字x\n");
    fixture.draw();
    const auto& area = fixture.view.text_area();
    const auto hit = [&](float column, float row) {
        return fixture.view.hit(fixture.style, *fixture.file, area.x + column * 10,
                                area.y + row * 20 + 5);
    };
    LAPILLI_CHECK_EQ(hit(1.1F, 0), std::size_t{1});
    LAPILLI_CHECK_EQ(hit(50, 0), std::size_t{3});
    LAPILLI_CHECK_EQ(hit(2, 1), std::size_t{7});
    LAPILLI_CHECK_EQ(hit(0, 10), fixture.file->document().text().size());
    fixture.file->document().select(Selection::caret(7));
    fixture.draw();
    LAPILLI_CHECK(fixture.view.caret_area().x == area.x + 20 &&
                  fixture.view.caret_area().y == area.y + 20);
    LAPILLI_CHECK(fixture.shown() == U"abc漢字x");
}

LAPILLI_TEST("変換中の文字は本文を変えずに、カーソルの位置へ描く") {
    Fixture fixture("ab");
    fixture.file->document().select(Selection::caret(1));
    const auto version = fixture.file->document().version();
    view::Preedit preedit{.text = "かな", .caret = 6, .clauses = {{0, 3, true}, {3, 6, false}}};
    fixture.draw(preedit);
    LAPILLI_CHECK(fixture.shown() == U"aかなb");
    LAPILLI_CHECK(fixture.view.caret_area().x == fixture.view.text_area().x + 50);
    LAPILLI_CHECK(fixture.file->document().version() == version &&
                  fixture.file->document().text().str() == "ab");
    const auto lines = std::ranges::count_if(fixture.scene.items(), [&](const scene::Item& item) {
        return item.color == fixture.style.theme->composition &&
               item.rect.y >= fixture.view.text_area().y;
    });
    LAPILLI_CHECK_EQ(lines, 2);
}

LAPILLI_TEST("検索の一致は、見えている段に分けて塗る") {
    Fixture fixture("ab ab\nab");
    fixture.file->document().select({3, 5});
    fixture.decoration.marks = {{0, 2, false}, {3, 5, true}, {6, 8, false}};
    fixture.draw();
    const auto count = [&](scene::Color color) {
        return std::ranges::count_if(fixture.scene.items(),
                                     [&](const scene::Item& item) { return item.color == color; });
    };
    LAPILLI_CHECK_EQ(count(fixture.style.theme->match), 2);
    LAPILLI_CHECK_EQ(count(fixture.style.theme->current_match), 1);
    LAPILLI_CHECK_EQ(count(fixture.style.theme->selection), 0);
}

LAPILLI_TEST("行番号は、数え終わる前でも近くなら正しく、相対にもできる") {
    std::string text;
    for (int i = 0; i < 200; ++i) text += "x\n";
    Fixture fixture(text);
    fixture.style.relative_numbers = true;
    fixture.draw();
    fixture.file->document().select(Selection::caret(4));
    fixture.draw();
    std::u32string numbers;
    for (const auto& item : fixture.scene.items())
        if (item.kind == scene::Item::Kind::Glyph && item.rect.x < fixture.view.text_area().x &&
            item.rect.y >= fixture.view.text_area().y)
            numbers += item.codepoint;
    LAPILLI_CHECK(numbers.starts_with(U"21312"));
}

LAPILLI_TEST("スクロールバーのつまみは、動かした位置と本文の位置が合う") {
    std::string text;
    for (int i = 0; i < 5000; ++i) text += "0123456789\n";
    Fixture fixture(text);
    fixture.draw();
    for (const double wanted : {0.0, 0.25, 0.5, 0.9}) {
        fixture.file->viewport().jump(fixture.file->document().text(), wanted);
        fixture.draw();
        const auto thumb = fixture.view.thumb(*fixture.file);
        LAPILLI_CHECK(std::abs(fixture.view.fraction_at(*fixture.file, thumb.y) - wanted) < 0.01);
    }
}

LAPILLI_TEST("役割の色で描き、変換中の文字を挟んでも後ろの色がずれない") {
    Fixture fixture("int main");
    fixture.decoration.colors = {{0, 3, syntax::Role::Type}, {4, 8, syntax::Role::Function}};
    const auto color_at = [&](char32_t value) {
        for (const auto& item : fixture.scene.items())
            if (item.kind == scene::Item::Kind::Glyph && item.codepoint == value &&
                item.rect.y >= fixture.view.text_area().y)
                return item.color;
        return scene::Color{};
    };
    const auto& theme = *fixture.style.theme;
    fixture.draw();
    LAPILLI_CHECK(color_at(U't') == theme.type);
    LAPILLI_CHECK(color_at(U'm') == theme.function);
    fixture.file->document().select(Selection::caret(1));
    fixture.draw({.text = "漢", .caret = 3, .clauses = {}});
    LAPILLI_CHECK(color_at(U'漢') == theme.foreground);
    LAPILLI_CHECK(color_at(U't') == theme.type);
    LAPILLI_CHECK(color_at(U'm') == theme.function);
}

LAPILLI_TEST("記号を出すと、改行の種類、タブ、全角の空白、終わりが見分けられる") {
    Fixture f("a\tb\r\n\u3000c\n\nend");
    f.draw();
    const auto plain = f.scene.items().size();
    const auto count = [&](char32_t value) {
        return std::ranges::count_if(f.scene.items(),
                                     [&](const auto& item) { return item.codepoint == value; });
    };
    LAPILLI_CHECK(count(U'↵') == 0 && count(U'^') == 0);
    f.style.marks = true;
    f.draw();
    LAPILLI_CHECK(count(U'↵') == 1 && count(U'↓') == 2 && count(U'^') == 1);
    LAPILLI_CHECK(count(U'[') == 1 && count(U'E') == 1 && count(U'O') == 1);
    LAPILLI_CHECK(f.scene.items().size() > plain);
}

LAPILLI_TEST("本文だけの画面では、本文が端まで広がる") {
    Fixture f("one\ntwo\n");
    f.style.line_numbers = f.style.show_ruler = f.style.scrollbar = false;
    f.draw();
    LAPILLI_CHECK(f.view.scrollbar_area().width == 0);
    LAPILLI_CHECK(f.view.text_area().y == 0);
    LAPILLI_CHECK(f.view.text_area().x + f.view.text_area().width == 1000);
}
