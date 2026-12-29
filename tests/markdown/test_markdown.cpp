// Domain: markdown
#include "velox/markdown/markdown.h"
#include "velox/markdown/page.h"

#include <lapilli/test/check.hpp>

using namespace velox;

namespace {

std::string html(std::string_view source, const markdown::RulesFor& rules = {}) {
    std::string out;
    for (const auto& block : markdown::render(source, rules)) out += block.html + "|";
    return out;
}

} // namespace

LAPILLI_TEST("よく使う書き方を、外側のまとまりごとの HTML にする") {
    LAPILLI_CHECK_EQ(html("# A *b*\n\ntext **x** `c<d`\nnext\n"),
                     std::string("<h1 id=\"a-b\">A <em>b</em></h1>|<p>text <strong>x</strong> "
                                 "<code>c&lt;d</code>\nnext</p>|"));
    LAPILLI_CHECK_EQ(html("- a\n- [x] b\n\n3. c\n"),
                     std::string("<ul><li>a</li><li class=\"task\"><input type=\"checkbox\" "
                                 "disabled checked>b</li></ul>|<ol start=\"3\"><li>c</li></ol>|"));
    LAPILLI_CHECK_EQ(html("|a|b|\n|-|:-:|\n|1|~~2~~|\n"),
                     std::string("<table><thead><tr><th>a</th><th class=\"center\">b</th></tr>"
                                 "</thead><tbody><tr><td>1</td><td class=\"center\"><del>2</del>"
                                 "</td></tr></tbody></table>|"));
    LAPILLI_CHECK_EQ(html("a &copy; &lt;b\n\n---\n"), std::string("<p>a &copy; &lt;b</p>|<hr>|"));
}

LAPILLI_TEST("生の HTML と危ない行き先を通さない") {
    LAPILLI_CHECK_EQ(html("<script>alert(1)</script>\n"),
                     std::string("<p>&lt;script&gt;alert(1)&lt;/script&gt;</p>|"));
    LAPILLI_CHECK_EQ(html("[a](javascript:alert) [b](JaVa&#115;cript:x) [c](x.md?a&b \"t\\\"\")"),
                     std::string("<p><a>a</a> <a>b</a> "
                                 "<a href=\"x.md?a&amp;b\" title=\"t&quot;\">c</a></p>|"));
    LAPILLI_CHECK_EQ(html("![x *y* \"](a.png)"),
                     std::string("<p><img src=\"a.png\" alt=\"x y &quot;\"></p>|"));
    LAPILLI_CHECK(html("![x](data:text/html,1)").contains("<img alt="));
}

LAPILLI_TEST("コードに色を付け、まとまりの元の位置を覚える") {
    syntax::LexerRules plain;
    plain.line_comments = {"//"};
    plain.keywords = {"int"};
    const auto rules = syntax::prepared(plain);
    const markdown::RulesFor find = [&](std::string_view language) {
        return language == "cpp" ? &rules : nullptr;
    };
    const std::string source = "# t\n\n```cpp title\nint a; // <c>\n```\n\n---\n\nend\n";
    const auto blocks = markdown::render(source, find);
    LAPILLI_CHECK_EQ(blocks.size(), 4U);
    LAPILLI_CHECK(blocks[1].html.contains("<span class=\"keyword\">int</span>") &&
                  blocks[1].html.contains("<span class=\"comment\">// &lt;c&gt;</span>"));
    LAPILLI_CHECK(blocks[0].begin == 2 && blocks[1].begin == source.find("int") &&
                  blocks[3].begin == source.find("end"));
    LAPILLI_CHECK(blocks[2].begin > blocks[1].begin && blocks[2].begin <= blocks[3].begin);
}

LAPILLI_TEST("変わったまとまりだけを差し替える") {
    const auto before = markdown::render("a\n\nb\n\nc\n", {});
    const auto after = markdown::render("a\n\nB\n\nx\n\nc\n", {});
    const auto patch = markdown::difference(before, after);
    LAPILLI_CHECK(patch.at == 1 && patch.removed == 1 && patch.added == 2);
    const auto none = markdown::difference(before, before);
    LAPILLI_CHECK(none.removed == 0 && none.added == 0);
    const auto shorter =
        markdown::difference(markdown::render("a\n\na\n", {}), markdown::render("a\n", {}));
    LAPILLI_CHECK(shorter.removed == 1 && shorter.added == 0);
}

LAPILLI_TEST("ページへの知らせは JSON で、差し替えた分の中身だけを送る") {
    const auto blocks = markdown::render("a\n\n\"b\"\n", {});
    const auto patch = markdown::difference(markdown::render("a\n", {}), blocks);
    LAPILLI_CHECK_EQ(markdown::patch_message(patch, blocks, std::vector<std::size_t>{0, 2}),
                     std::string(R"({"at":1,"html":["<p>&quot;b&quot;</p>"],"lines":[0,2],)"
                                 R"("removed":0,"type":"patch"})"));
    const auto event = markdown::parse_event(R"({"line":2.5})");
    LAPILLI_CHECK(event.line == 2.5 && event.open.empty());
    LAPILLI_CHECK(markdown::parse_event(R"({"open":"x.md"})").open == "x.md");
    LAPILLI_CHECK(!markdown::parse_event("[").line);
    const auto page = markdown::still_page("<t>", {{"muted", "#112233"}}, "file:///a/", blocks);
    LAPILLI_CHECK(page.contains("--muted: #112233;") && page.contains("script-src 'none'") &&
                  page.contains("<title>&lt;t>") && page.contains("<section><p>a</p></section>"));
}
