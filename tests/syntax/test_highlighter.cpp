// Domain: syntax
#include "velox/syntax/highlighter.h"
#include "velox/syntax/language.h"

#include <lapilli/test/check.hpp>

#include <chrono>
#include <string>
#include <thread>

using namespace velox;
using namespace velox::syntax;

namespace {

struct Fixture {
    base::JobPool pool{2};
    base::Mailbox mailbox;
    editor::Document document;
    Highlighter highlighter{pool, mailbox};
    std::string language = "C++";

    explicit Fixture(const std::string& text)
        : document(text::Text::from_string(text).with_counts()) {
        highlighter.set_language(language, known_rules(language));
    }
    const std::vector<Span>& now(Window window) { return highlighter.spans(document, window); }
    /// 裏の仕事が落ち着くまで待ってからの色。
    const std::vector<Span>& settled(Window window) {
        for (int i = 0; i < 5'000; ++i) {
            static_cast<void>(now(window));
            if (highlighter.settled(document)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            mailbox.drain();
        }
        LAPILLI_CHECK(highlighter.settled(document));
        return now(window);
    }
    [[nodiscard]] Window all() const { return {0, document.text().size()}; }
    /// word の n 番目の役割。
    [[nodiscard]] Role role(const std::vector<Span>& spans, std::string_view word,
                            int n = 0) const {
        const std::string text = document.text().str();
        std::size_t at = text.find(word);
        while (n-- > 0) at = text.find(word, at + 1);
        for (const auto& span : spans)
            if (span.begin <= at && at < span.end) return span.role;
        return Role::Plain;
    }
};

constexpr std::string_view kSource = R"(namespace app {
struct point { int width; };
enum class Color { red };
/* 説明 */ point make(int size) { return other(size); }
int area(const point& p) { return p.width * MAX_SIZE + ns::Color::parse("x"); }
}
)";

} // namespace

LAPILLI_TEST("最初は字句だけの色を返し、裏の解析が済むと名前の色を直す") {
    Fixture fixture{std::string(kSource)};
    const auto first = fixture.now(fixture.all());
    LAPILLI_CHECK(fixture.role(first, "namespace") == Role::Keyword);
    LAPILLI_CHECK(fixture.role(first, "説明") == Role::Comment);
    LAPILLI_CHECK(fixture.role(first, "point") == Role::Plain);

    const auto spans = fixture.settled(fixture.all());
    LAPILLI_CHECK(fixture.role(spans, "namespace") == Role::Keyword);
    LAPILLI_CHECK(fixture.role(spans, "説明") == Role::Comment);
    LAPILLI_CHECK(fixture.role(spans, "\"x\"") == Role::String);
    LAPILLI_CHECK(fixture.role(spans, "int") == Role::Type);
    LAPILLI_CHECK(fixture.role(spans, "app") == Role::Namespace);
    LAPILLI_CHECK(fixture.role(spans, "point", 1) == Role::Type);
    LAPILLI_CHECK(fixture.role(spans, "make") == Role::Function);
    LAPILLI_CHECK(fixture.role(spans, "other") == Role::Function);
    LAPILLI_CHECK(fixture.role(spans, "width", 1) == Role::Property);
    LAPILLI_CHECK(fixture.role(spans, "MAX_SIZE") == Role::Constant);
    LAPILLI_CHECK(fixture.role(spans, "red") == Role::Constant);
    LAPILLI_CHECK(fixture.role(spans, "parse") == Role::Function);
    LAPILLI_CHECK(fixture.role(spans, "size", 1) == Role::Plain);
    for (std::size_t i = 1; i < spans.size(); ++i)
        LAPILLI_CHECK(spans[i - 1].end <= spans[i].begin);
}

LAPILLI_TEST("編集した直後は前の色をずらして使い、解析が済むと最初から解析したものと同じになる") {
    Fixture fixture{std::string(kSource)};
    static_cast<void>(fixture.settled(fixture.all()));
    const std::size_t at = kSource.find("struct");
    fixture.document.edit(at, at, "// 新しい行\n");
    const auto shifted = fixture.now(fixture.all());
    LAPILLI_CHECK(fixture.role(shifted, "point", 1) == Role::Type);
    LAPILLI_CHECK(fixture.role(shifted, "新しい行") == Role::Comment);
    fixture.document.edit(at, at, "/* ");
    LAPILLI_CHECK(fixture.role(fixture.now(fixture.all()), "point") == Role::Comment);
    LAPILLI_CHECK(fixture.document.undo());
    const auto after = fixture.settled(fixture.all());
    Fixture fresh{fixture.document.text().str()};
    LAPILLI_CHECK(after == fresh.settled(fresh.all()));
}

LAPILLI_TEST("大きなファイルでは、見えている所の周りだけを解析する") {
    std::string text;
    while (text.size() < Highlighter::kWholeTree + 1000)
        text += "inline point scaled(const point& p) { return {p.width * 2, p.height * 2}; }\n";
    Fixture fixture{text};
    const std::size_t begin = text.find('\n', text.size() / 2) + 1;
    const auto spans = fixture.settled({begin, begin + 2000});
    LAPILLI_CHECK(!spans.empty());
    const auto role_at = [&](std::string_view word) {
        const std::size_t at = text.find(word, begin);
        for (const auto& span : spans)
            if (span.begin <= at && at < span.end) return span.role;
        return Role::Plain;
    };
    LAPILLI_CHECK(role_at("scaled") == Role::Function);
    LAPILLI_CHECK(role_at("width") == Role::Property);
    LAPILLI_CHECK(role_at("point") == Role::Type);
}

LAPILLI_TEST("解析の途中で閉じても、結果は捨てられる") {
    std::string text;
    while (text.size() < 2'000'000) text += kSource;
    auto fixture = std::make_unique<Fixture>(text);
    static_cast<void>(fixture->now({0, 1000}));
    fixture.reset();
}
