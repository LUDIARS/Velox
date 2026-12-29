// Domain: search
#include "velox/search/finder.h"

#include <lapilli/test/check.hpp>

#include <random>
#include <regex>

using namespace velox;
using search::Match;
using search::Pattern;
using search::Query;
using text::Text;

namespace {

std::vector<std::string> all(const Query& query, const std::string& text) {
    const auto pattern = Pattern::compile(query);
    if (!pattern) return {"error: " + pattern.error().message};
    std::vector<std::string> out;
    for (std::size_t at = 0;;) {
        const auto match = pattern->find(text, at);
        if (!match) return out;
        out.push_back(text.substr(match->begin, match->end - match->begin));
        at = match->end;
    }
}
using List = std::vector<std::string>;

} // namespace

LAPILLI_TEST("固定の文字列は、大文字と小文字の区別と単語の単位を守る") {
    LAPILLI_CHECK((all({.text = "Foo"}, "foo Foo fooFOO") == List{"foo", "Foo", "foo", "FOO"}));
    LAPILLI_CHECK((all({.text = "Foo", .match_case = true}, "foo Foo fooFOO") == List{"Foo"}));
    LAPILLI_CHECK(
        (all({.text = "foo", .whole_word = true}, "foo fooFOO foo_ (foo)") == List{"foo", "foo"}));
    LAPILLI_CHECK((all({.text = "表示", .whole_word = true}, "表示する 再表示 表示") ==
                   List{"表示", "表示"}));
    LAPILLI_CHECK((all({.text = "É"}, "éÉe") == List{"é", "É"}));
    LAPILLI_CHECK((all({.text = "a.b"}, "axb a.b") == List{"a.b"}));
}

LAPILLI_TEST("正規表現は行ごとに照合し、RE2 に無い書き方は PCRE2 で照合する") {
    LAPILLI_CHECK((all({.text = "^\\w+$", .regex = true}, "ab\ncd e\nfg") == List{"ab", "fg"}));
    LAPILLI_CHECK((all({.text = "[^x]+", .regex = true}, "ab\r\ncd") == List{"ab", "cd"}));
    LAPILLI_CHECK((all({.text = "a*", .regex = true}, "baac") == List{"aa"}));
    LAPILLI_CHECK(
        (all({.text = "(?<=\\()\\w+(?=\\))", .regex = true}, "(ab) cd (ef)") == List{"ab", "ef"}));
    LAPILLI_CHECK((all({.text = "(\\w)\\1", .regex = true}, "hello\noo") == List{"ll", "oo"}));
    LAPILLI_CHECK((all({.text = "(?<!x)\\s+", .regex = true}, "a \n b") == List{" ", " "}));
    LAPILLI_CHECK(Pattern::compile({.text = "\\d+", .regex = true})->engine() == "RE2");
    LAPILLI_CHECK(Pattern::compile({.text = "a(?=b)", .regex = true})->engine() == "PCRE2");
    const auto wrong = Pattern::compile({.text = "ab(c", .regex = true});
    LAPILLI_CHECK(!wrong && wrong.error().message.contains(")") &&
                  wrong.error().offset == std::size_t{4});
    LAPILLI_CHECK(!Pattern::compile({.text = ""}));
}

LAPILLI_TEST("必ず入る文字列で行を絞っても、一致は変わらない") {
    LAPILLI_CHECK((all({.text = "\\btask_\\w+\\(", .regex = true, .match_case = true},
                       "xtask_a( task_b(1) task_c\nTask_d( task_e(task_f(") ==
                   List{"task_b(", "task_e(", "task_f("}));
    // ſ と K (ケルビン) は、区別しない検索では s と k に一致する。
    LAPILLI_CHECK((all({.text = "tasks?\\d", .regex = true}, "TA\u017F\u212A1 tasks2 task") ==
                   List{"TA\u017F\u212A1", "tasks2"}));
    // 候補が詰まっていて、続けて照合するほうに切り替わる所。
    std::string dense;
    for (int i = 0; i < 100; ++i) dense += "aaaa\n";
    LAPILLI_CHECK(
        (all({.text = "aaa.b", .regex = true}, dense + "aaacb aaadb") == List{"aaacb", "aaadb"}));
    LAPILLI_CHECK((all({.text = "^return$", .regex = true}, "return\n return\nreturn") ==
                   List{"return", "return"}));
}

LAPILLI_TEST("並列の検索は、断片の切れ目や部分の境目でも取りこぼさない") {
    std::mt19937 random(11);
    std::string expected;
    while (expected.size() < 5'000'000) {
        expected += random() % 5 == 0 ? "needle" : random() % 9 == 0 ? "\n" : "nee dle";
    }
    Text text = Text::from_string(expected);
    for (int i = 0; i < 200; ++i) {
        const std::size_t at = random() % expected.size();
        text = text.replace(at, at + 1, "e\nn");
        expected.replace(at, 1, "e\nn");
    }
    base::JobPool pool(3);
    for (const auto& query :
         {Query{.text = "needle"}, Query{.text = "e\nn"}, Query{.text = "ne+dle", .regex = true}}) {
        std::vector<Match> wanted;
        const auto pattern = Pattern::compile(query).value();
        for (std::size_t at = 0;;) {
            const auto match = pattern.find(expected, at);
            if (!match) break;
            wanted.push_back(*match);
            at = match->end;
        }
        const auto found = search::find_all(text, pattern, pool, {});
        LAPILLI_CHECK(!found.truncated && found.matches == wanted);
        LAPILLI_CHECK(wanted.size() > 100);
        const auto near = search::find_lines(text, pattern, 1'000'000, 1'002'000);
        std::vector<Match> visible;
        for (const auto& match : wanted)
            if (match.end > 1'000'000 && match.begin < 1'002'000) visible.push_back(match);
        LAPILLI_CHECK(near == visible);
    }
    const auto few = search::find_all(text, Pattern::compile({.text = "e"}).value(), pool, {}, 100);
    LAPILLI_CHECK(few.truncated && few.matches.size() == 100);
    base::CancelFlag cancel;
    cancel.cancel();
    LAPILLI_CHECK(
        search::find_all(text, Pattern::compile({.text = "e"}).value(), pool, cancel).cancelled);
}

LAPILLI_TEST("次と前の一致は、端まで行ったら反対の端へ戻る") {
    const std::vector<Match> matches{{2, 4}, {6, 8}, {10, 12}};
    LAPILLI_CHECK_EQ(search::nearest(matches, 0, true), std::size_t{0});
    LAPILLI_CHECK_EQ(search::nearest(matches, 4, true), std::size_t{1});
    LAPILLI_CHECK_EQ(search::nearest(matches, 11, true), std::size_t{0});
    LAPILLI_CHECK_EQ(search::nearest(matches, 6, false), std::size_t{0});
    LAPILLI_CHECK_EQ(search::nearest(matches, 1, false), std::size_t{2});
}

LAPILLI_TEST("置き換えは $1 などを中身に直し、1 回の編集になる") {
    base::JobPool pool(1);
    const auto run = [&](const Query& query, const std::string& before,
                         std::string_view replacement) {
        const Text text = Text::from_string(before);
        const auto pattern = Pattern::compile(query).value();
        const auto found = search::find_all(text, pattern, pool, {});
        const auto rewrite = search::replace_all(text, pattern, found.matches, replacement);
        return text.replace(rewrite.change.begin, rewrite.change.old_end, rewrite.replacement)
            .str();
    };
    LAPILLI_CHECK_EQ(run({.text = "(\\w+)=(\\w+)", .regex = true}, "a=b\nc=d;", "$2=$1$$"),
                     std::string("b=a$\nd=c$;"));
    LAPILLI_CHECK_EQ(run({.text = "(?<=x)(\\d)", .regex = true}, "x1 y2 x3", "<$1>"),
                     std::string("x<1> y2 x<3>"));
    LAPILLI_CHECK_EQ(run({.text = "aa"}, "aaaaa", "$1"), std::string("$1$1a"));
    LAPILLI_CHECK_EQ(run({.text = ";", .regex = true}, "a;b", "\\n\\t"), std::string("a\n\tb"));
}
