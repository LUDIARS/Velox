// Domain: editing
#include "velox/editor/commands.h"

#include <lapilli/test/check.hpp>

#include <concepts>

using namespace velox::editor;
using velox::text::Text;

namespace {

/// "ab|cd" は | にカーソル、"a[bc|d" は [ から | までの選択。
Document make(std::string marked) {
    std::size_t anchor = marked.find('[');
    if (anchor != std::string::npos) marked.erase(anchor, 1);
    const std::size_t head = marked.find('|');
    marked.erase(head, 1);
    if (anchor != std::string::npos && anchor > head) --anchor;
    Document document(Text::from_string(marked));
    document.select({anchor == std::string::npos ? head : anchor, head});
    return document;
}

std::string show(const Document& document) {
    std::string out = document.text().str();
    const auto [anchor, head] = document.selection();
    if (anchor == head) return out.insert(head, "|");
    if (anchor < head) return out.insert(head, "|").insert(anchor, "[");
    return out.insert(anchor, "[").insert(head, "|");
}

const Style kSpaces{.tab_width = 4, .insert_spaces = true, .line_break = "\n"};
const Style kTabs{.tab_width = 4, .insert_spaces = false, .line_break = "\r\n"};

template <std::invocable<Document&> Fn>
std::string after(std::string marked, Fn&& change) {
    Document document = make(std::move(marked));
    change(document);
    return show(document);
}

} // namespace

LAPILLI_TEST("改行は前の行の字下げを引き継ぐ") {
    LAPILLI_CHECK_EQ(after("  ab|cd", [](auto& d) { break_line(d, kSpaces); }),
                     std::string("  ab\n  |cd"));
    LAPILLI_CHECK_EQ(after("\t|ab", [](auto& d) { break_line(d, kTabs); }),
                     std::string("\t\r\n\t|ab"));
    LAPILLI_CHECK_EQ(after(" |  ab", [](auto& d) { break_line(d, kSpaces); }),
                     std::string(" \n |  ab"));
}

LAPILLI_TEST("タブは次の桁まで空白を入れ、複数行の選択では字下げする") {
    LAPILLI_CHECK_EQ(after("ab|", [](auto& d) { insert_tab(d, kSpaces); }), std::string("ab  |"));
    LAPILLI_CHECK_EQ(after("漢a|", [](auto& d) { insert_tab(d, kSpaces); }), std::string("漢a |"));
    LAPILLI_CHECK_EQ(after("a[b\n\ncd|", [](auto& d) { insert_tab(d, kSpaces); }),
                     std::string("    a[b\n\n    cd|"));
    LAPILLI_CHECK_EQ(after("[ab\n|cd", [](auto& d) { indent(d, kTabs); }),
                     std::string("[\tab\n|cd"));
    LAPILLI_CHECK_EQ(after("      a[b\n\tcd\n  e|f", [](auto& d) { outdent(d, kSpaces); }),
                     std::string("  a[b\ncd\ne|f"));
    LAPILLI_CHECK_EQ(after("  |  ab", [](auto& d) { outdent(d, kSpaces); }), std::string("|ab"));
}

LAPILLI_TEST("行の削除、複製、移動は、末尾に改行の無い行でも形を保つ") {
    LAPILLI_CHECK_EQ(after("a\nb|b\nc", [](auto& d) { delete_lines(d); }), std::string("a\n|c"));
    LAPILLI_CHECK_EQ(after("a\r\nb|b", [](auto& d) { delete_lines(d); }), std::string("|a"));
    LAPILLI_CHECK_EQ(after("a|b", [](auto& d) { delete_lines(d); }), std::string("|"));
    LAPILLI_CHECK_EQ(after("a|b\nc", [](auto& d) { duplicate_lines(d, kSpaces); }),
                     std::string("ab\na|b\nc"));
    LAPILLI_CHECK_EQ(after("a|b", [](auto& d) { duplicate_lines(d, kSpaces); }),
                     std::string("ab\na|b"));
    LAPILLI_CHECK_EQ(after("a|1\nb2", [](auto& d) { move_lines(d, true, kSpaces); }),
                     std::string("b2\na|1"));
    LAPILLI_CHECK_EQ(after("a1\r\nb|2", [](auto& d) { move_lines(d, false, kTabs); }),
                     std::string("b|2\r\na1"));
    LAPILLI_CHECK_EQ(after("a\n[b\nc|\nd\n", [](auto& d) { move_lines(d, true, kSpaces); }),
                     std::string("a\nd\n[b\nc|\n"));
    LAPILLI_CHECK_EQ(after("a|\nb", [](auto& d) { move_lines(d, false, kSpaces); }),
                     std::string("a|\nb"));
}

LAPILLI_TEST("消す、コピー、切り取り、貼り付け") {
    LAPILLI_CHECK_EQ(after("か\u3099|x", [](auto& d) { erase(d, false, false); }),
                     std::string("|x"));
    LAPILLI_CHECK_EQ(after("foo bar|", [](auto& d) { erase(d, false, true); }),
                     std::string("foo |"));
    LAPILLI_CHECK_EQ(after("a|\r\nb", [](auto& d) { erase(d, true, false); }), std::string("a|b"));
    LAPILLI_CHECK_EQ(after("|", [](auto& d) { erase(d, false, false); }), std::string("|"));
    LAPILLI_CHECK_EQ(after("a[bc|d", [](auto& d) { cut(d); }), std::string("a|d"));
    LAPILLI_CHECK_EQ(copy(make("a\nb|b\nc")).text, std::string("bb\n"));
    LAPILLI_CHECK_EQ(after("|", [](auto& d) { paste(d, "a\r\nb\rc\n", kSpaces); }),
                     std::string("a\nb\nc\n|"));
    LAPILLI_CHECK_EQ(with_line_breaks("a\nb\r\n", "\r\n"), std::string("a\r\nb\r\n"));
}
