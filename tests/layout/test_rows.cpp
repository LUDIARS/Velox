// Domain: layout
#include "velox/layout/viewport.h"

#include <lapilli/test/check.hpp>

using namespace velox;
using layout::Options;
using layout::Row;
using text::Text;

namespace {

/// 前から順にたどった段と、後ろからたどった段、途中の位置から求めた段が一致することを確かめて返す。
std::vector<Row> all_rows(const Text& text, const Options& options) {
    std::vector<Row> rows;
    std::optional<Row> row = layout::row_at(text, 0, options);
    while (row) {
        rows.push_back(*row);
        row = layout::next_row(text, *row, options);
    }
    std::optional<Row> back = layout::row_at(text, text.size(), options);
    for (std::size_t i = rows.size(); i-- > 0;) {
        LAPILLI_CHECK(back.has_value());
        LAPILLI_CHECK_EQ(back->begin, rows[i].begin);
        LAPILLI_CHECK(*back == rows[i]);
        LAPILLI_CHECK(layout::row_at(text, rows[i].begin, options) == rows[i]);
        back = layout::previous_row(text, *back, options);
    }
    LAPILLI_CHECK(!back);
    return rows;
}

std::vector<std::string> contents(const Text& text, const Options& options) {
    std::vector<std::string> out;
    for (const auto& row : all_rows(text, options)) out.push_back(text.slice(row.begin, row.end));
    return out;
}

} // namespace

LAPILLI_TEST("改行ごとに段を作り、CRLF の CR は中身に入れない") {
    const auto rows = contents(Text::from_string("one\r\n\ntwo\n"), {});
    LAPILLI_CHECK(rows == std::vector<std::string>({"one", "", "two", ""}));
    LAPILLI_CHECK(contents(Text::from_string(""), {}) == std::vector<std::string>({""}));
}

LAPILLI_TEST("折り返しは空白の後か全角文字の境目で切る") {
    const Options options{.columns = 10, .wrap = true};
    LAPILLI_CHECK(contents(Text::from_string("alpha beta gamma\nx"), options) ==
                  std::vector<std::string>({"alpha beta ", "gamma", "x"}));
    LAPILLI_CHECK(contents(Text::from_string("あいうえおかきく"), options) ==
                  std::vector<std::string>({"あいうえお", "かきく"}));
    LAPILLI_CHECK(contents(Text::from_string("abcdefghijklmnopqrstuvw"), options) ==
                  std::vector<std::string>({"abcdefghij", "klmnopqrst", "uvw"}));
}

LAPILLI_TEST("巨大な行は桁数ごとの仮想の段になり、途中からも同じ区切りになる") {
    for (const std::string& ending : {std::string("\n"), std::string("\r\n"), std::string()}) {
        for (const std::size_t extra : {0, 1, 99, 100, 101}) {
            const std::string line = std::string(layout::kLongLine + 5000 - 4 + extra, 'x');
            const Text text =
                Text::from_string("head\n" + line + ending + (ending.empty() ? "" : "tail"));
            const auto rows = contents(text, {.columns = 100});
            LAPILLI_CHECK_EQ(rows.size(), 1 + (line.size() + 99) / 100 + (ending.empty() ? 0 : 1));
        }
    }
    std::string japanese;
    while (japanese.size() < layout::kLongLine * 2) japanese += "漢a字";
    const Text text = Text::from_string(japanese);
    std::string joined;
    for (const auto& row : contents(text, {.columns = 80})) {
        LAPILLI_CHECK_EQ(row.find("\x80"), std::string::npos);
        joined += row;
    }
    LAPILLI_CHECK(joined == japanese);
}

LAPILLI_TEST("桁と位置を行き来できる") {
    const Text text = Text::from_string("a\t日本b\xE3\x81\x8B\xE3\x82\x99!");
    const Row row = layout::row_at(text, 0, {});
    LAPILLI_CHECK_EQ(layout::column_of(text, row, 2, {}), 4);
    LAPILLI_CHECK_EQ(layout::column_of(text, row, 8, {}), 8);
    LAPILLI_CHECK_EQ(layout::offset_at(text, row, 4, {}), std::size_t{2});
    LAPILLI_CHECK_EQ(layout::offset_at(text, row, 5.2, {}), std::size_t{5});
    LAPILLI_CHECK_EQ(layout::offset_at(text, row, 99, {}), text.size());
    LAPILLI_CHECK_EQ(layout::offset_at(text, row, 11, {}), std::size_t{15}); // 濁点の後
    std::vector<layout::Glyph> glyphs;
    layout::shape(text, row, {}, 4, 8, glyphs);
    LAPILLI_CHECK_EQ(glyphs.size(), std::size_t{2});
    LAPILLI_CHECK(glyphs[0].value == U'日' && glyphs[1].column == 6);
}

LAPILLI_TEST("見える範囲を動かす") {
    std::string bytes;
    for (int i = 0; i < 1000; ++i) bytes += "line " + std::to_string(i) + "\n";
    const Text text = Text::from_string(bytes);
    layout::Viewport view;
    view.resize(40, 10);
    std::vector<Row> rows;
    const auto first_line = [&] { return text.line_of(view.top()); };
    view.scroll(text, 3.25);
    LAPILLI_CHECK_EQ(first_line(), std::size_t{3});
    LAPILLI_CHECK_EQ(view.hidden(), 0.25);
    view.scroll(text, -1.5);
    LAPILLI_CHECK(first_line() == 1 && view.hidden() == 0.75);
    view.scroll(text, -100);
    LAPILLI_CHECK(view.top() == 0 && view.hidden() == 0);
    view.reveal(text, text.line_start(9));
    LAPILLI_CHECK_EQ(first_line(), std::size_t{0});
    view.reveal(text, text.line_start(10));
    LAPILLI_CHECK_EQ(first_line(), std::size_t{1});
    view.reveal(text, text.line_start(500));
    LAPILLI_CHECK_EQ(first_line(), std::size_t{495});
    view.reveal(text, text.line_start(490));
    LAPILLI_CHECK_EQ(first_line(), std::size_t{490});
    view.jump(text, 1.0);
    view.visible(text, rows);
    LAPILLI_CHECK(rows.size() == 1 && !rows[0].has_next);
}
