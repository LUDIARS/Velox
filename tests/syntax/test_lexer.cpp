// Domain: syntax
#include "velox/syntax/language.h"
#include "velox/syntax/lex_states.h"

#include <lapilli/test/check.hpp>

#include <random>
#include <string>

using namespace velox;
using namespace velox::syntax;

namespace {

/// 役割を 1 文字ずつの記号で並べる。色の無い所は空白。
std::string roles(std::string_view text, const LexerRules& rules, LexState state = {}) {
    constexpr std::string_view kLetters = " cktfsnxp_N";
    std::vector<Span> spans;
    lex(text, rules, state, 0, &spans);
    std::string out(text.size(), ' ');
    for (const auto& span : spans)
        for (std::size_t i = span.begin; i < span.end; ++i)
            out[i] = kLetters[static_cast<std::size_t>(span.role)];
    return out;
}

const LexerRules& cpp() {
    static const LexerRules rules = known_rules("C++");
    return rules;
}

} // namespace

LAPILLI_TEST("C++ の語、文字列、数、コメントに色を付ける") {
    LAPILLI_CHECK_EQ(roles("return foo(1'000, \"a\\\"b\"); // 終", cpp()),
                     "kkkkkk fff nnnnn  ssssss   ccccc" + std::string(1, 'c'));
    LAPILLI_CHECK_EQ(roles("int x = 0x1F + 1e-5f;", cpp()), std::string("ttt     nnnn   nnnnn "));
    LAPILLI_CHECK_EQ(roles("a /* b\n c */ if", cpp()), std::string("  cccccccccc kk"));
    LAPILLI_CHECK_EQ(roles("char c = '\\''; nullptr", cpp()),
                     std::string("tttt     ssss  xxxxxxx"));
    LAPILLI_CHECK_EQ(roles("auto r = R\"x(a)\" // )x\"; if", cpp()),
                     std::string("tttt     ssssssssssssss  kk"));
    LAPILLI_CHECK_EQ(roles("U'a' L\"b\" x", cpp()), std::string("ssss ssss  "));
}

LAPILLI_TEST("指令の行は 1 色にし、行末の \\ で次の行へ続ける") {
    LAPILLI_CHECK_EQ(roles("#include <a>  // x\nif", cpp()), std::string("pppppppp ppp  cccc kk"));
    LAPILLI_CHECK_EQ(roles("#define A \\\n  if B\nif", cpp()),
                     std::string("ppppppp p p   pp p kk"));
    LAPILLI_CHECK_EQ(roles("a # b", cpp()), std::string("     "));
}

LAPILLI_TEST("行末の \\ で続く文字列は、行ごとに読んでも途切れない") {
    const std::string source = "#define A \"x\\\ny\" b\nif";
    LAPILLI_CHECK_EQ(roles(source, cpp()), std::string("ppppppp p ssssss p kk"));
    LexState state;
    lex(std::string_view(source).substr(0, 14), cpp(), state, 0, nullptr);
    LAPILLI_CHECK(state.inside == LexState::Inside::Quoted);
    lex("y\" b\n", cpp(), state, 14, nullptr);
    LAPILLI_CHECK(state == LexState{});
}

LAPILLI_TEST("言語ごとの決まりを使う") {
    LAPILLI_CHECK_EQ(roles("x = \"\"\"a\n# b\"\"\" # c", known_rules("Python")),
                     std::string("    ssssssssss") + "s ccc");
    LAPILLI_CHECK_EQ(roles("f'a' f\"\"\"b\"\"\"", known_rules("Python")),
                     std::string("ssss  sssssss"));
    LAPILLI_CHECK_EQ(roles("if // #", known_rules("知らない言語")), std::string("       "));
}

LAPILLI_TEST("編集のたびに読み直した状態は、最初から読んだものと同じになる") {
    std::mt19937 random(7);
    const std::vector<std::string> parts{"/*", "*/",  "\"",           "R\"(", ")\"",
                                         "\n", "// ", "#define \\\n", "word "};
    std::string text;
    while (text.size() < 700'000) {
        text += "int value = 1;\n";
        if (random() % 300 == 0) text += parts[random() % parts.size()];
    }
    auto document = text::Text::from_string(text);
    LexStates states;
    while (!states.advance(document, cpp(), 1 << 20)) {}
    for (int i = 0; i < 200; ++i) {
        const std::size_t begin = random() % (document.size() + 1);
        const std::size_t end = std::min<std::size_t>(
            document.size(), begin + (random() % 4 == 0 ? random() % 100'000 : random() % 3));
        const std::string& added = parts[random() % parts.size()];
        document = document.replace(begin, end, added);
        states.apply({begin, end, begin + added.size()});
        // ときどき、読み終わる前に次の編集をする。
        if (i % 3 == 0) static_cast<void>(states.advance(document, cpp(), 1));
        if (i % 3 != 2) continue;
        while (!states.advance(document, cpp(), 1 << 20)) {}
        const std::string now = document.str();
        for (std::size_t at = 0; at < now.size(); at += 50'000) {
            const auto mark = states.before(document, at);
            LexState expected;
            lex(std::string_view(now).substr(0, mark.at), cpp(), expected, 0, nullptr);
            LAPILLI_CHECK(mark.state == expected);
        }
    }
}
