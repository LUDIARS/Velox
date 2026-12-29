// Domain: tests
// どの言語の決まりでも、色が本文の外に出ず、途中の行から読み直しても変わらないことを確かめる。
#include "../input.h"
#include "velox/syntax/language.h"
#include "velox/syntax/lexer.h"

#include <array>

using namespace velox;

namespace {

void check_spans(const std::vector<syntax::Span>& spans, std::size_t size) {
    std::size_t last = 0;
    for (const auto& span : spans) {
        fuzz::check(span.begin >= last && span.begin < span.end && span.end <= size);
        last = span.end;
    }
}

/// 途中の行から読み直しても、色は変わらない。
void check_lexer(const std::string& source, std::string_view language) {
    const auto rules = syntax::known_rules(language);
    std::vector<syntax::Span> whole;
    syntax::LexState state;
    syntax::lex(source, rules, state, 0, &whole);
    check_spans(whole, source.size());
    std::vector<syntax::Span> lines;
    syntax::LexState each;
    for (std::size_t at = 0; at < source.size();) {
        const std::size_t stop = source.find('\n', at);
        const std::size_t end = stop == std::string::npos ? source.size() : stop + 1;
        syntax::lex(std::string_view(source).substr(at, end - at), rules, each, at, &lines);
        at = end;
    }
    check_spans(lines, source.size());
    fuzz::check(each == state);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    constexpr std::array<std::string_view, 6> kLanguages{"C++",  "Python", "Rust",
                                                         "TOML", "YAML",   "TypeScript"};
    const auto language = kLanguages[input.number(kLanguages.size() - 1)];
    check_lexer(input.rest(), language);
    return 0;
}
