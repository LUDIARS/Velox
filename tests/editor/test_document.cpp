// Domain: editing
#include "velox/editor/document.h"
#include "velox/editor/motion.h"

#include <lapilli/test/check.hpp>

#include <random>

using namespace velox;
using editor::Document;
using editor::EditKind;
using editor::Selection;
using text::Text;

LAPILLI_TEST("続けた入力は 1 回で取り消せ、やり直せる") {
    Document document(Text::from_string("ab"));
    document.select(Selection::caret(1));
    for (const char* key : {"x", "y", "z"}) {
        const std::size_t at = document.selection().head;
        document.edit(at, at, key, EditKind::Typing);
    }
    LAPILLI_CHECK(document.text().str() == "axyzb" && document.modified());
    document.edit(4, 4, "\n", EditKind::Typing);
    LAPILLI_CHECK(document.undo());
    LAPILLI_CHECK_EQ(document.text().str(), std::string("axyzb"));
    LAPILLI_CHECK(document.undo());
    LAPILLI_CHECK_EQ(document.text().str(), std::string("ab"));
    LAPILLI_CHECK(document.selection() == Selection::caret(1));
    LAPILLI_CHECK(!document.modified() && !document.undo());
    LAPILLI_CHECK(document.last_change() == (editor::Change{1, 4, 1}));
    LAPILLI_CHECK(document.redo() && document.redo() && !document.redo());
    LAPILLI_CHECK_EQ(document.text().str(), std::string("axyz\nb"));
}

LAPILLI_TEST("まとめた変更は、1 つずつ当てた結果と同じ範囲を表す") {
    std::mt19937 random(3);
    for (int round = 0; round < 500; ++round) {
        std::string before(20 + random() % 20, 'a');
        std::string after = before;
        editor::Change total;
        for (int step = 0; step < 4; ++step) {
            const std::size_t begin = random() % (after.size() + 1);
            const std::size_t end = begin + random() % (after.size() - begin + 1);
            const std::string added(random() % 5, static_cast<char>('b' + step));
            after.replace(begin, end - begin, added);
            const editor::Change change{begin, end, begin + added.size()};
            total = step == 0 ? change : editor::merge(total, change);
        }
        std::string rebuilt = before;
        rebuilt.replace(total.begin, total.old_end - total.begin,
                        after.substr(total.begin, total.new_end - total.begin));
        LAPILLI_CHECK_EQ(rebuilt, after);
    }
}

LAPILLI_TEST("保存、付け替え、読み直しで未保存の印が正しく変わる") {
    auto storage = std::make_shared<text::Storage>(std::string("one\ntwo\n"));
    Document document{Text(storage)};
    document.edit(0, 0, "zero\n");
    const Text saved = document.text();
    document.edit(0, 0, "!");
    document.mark_saved(saved);
    LAPILLI_CHECK(document.modified());
    document.undo();
    LAPILLI_CHECK(!document.modified());
    base::JobPool pool(1);
    auto copy = std::make_shared<text::Storage>(std::string("one\ntwo\n"));
    copy->set_index(copy->count_lines(pool, {}));
    document.rebase(copy);
    document.adopt_counts();
    LAPILLI_CHECK(!document.modified());
    LAPILLI_CHECK_EQ(document.text().line_count(), std::size_t{4});
    LAPILLI_CHECK(document.undo());
    LAPILLI_CHECK_EQ(document.text().str(), std::string("one\ntwo\n"));
    LAPILLI_CHECK(document.modified());
    document.reset(Text::from_string("x"));
    LAPILLI_CHECK(!document.modified() && !document.can_undo() && document.selection().end() <= 1);
}

LAPILLI_TEST("文字と単語の移動は、結合文字、絵文字、CRLF をまとめる") {
    const std::string family = "👨‍👩‍👧";
    const std::string bytes = "a\r\nか\xE3\x82\x99" + family + "🇯🇵🇺🇸b";
    const Text text = Text::from_string(bytes);
    std::vector<std::size_t> stops{0};
    while (stops.back() < text.size()) stops.push_back(editor::next_character(text, stops.back()));
    LAPILLI_CHECK_EQ(stops.size(), std::size_t{8});
    for (std::size_t i = stops.size() - 1; i > 0; --i)
        LAPILLI_CHECK_EQ(editor::previous_character(text, stops[i]), stops[i - 1]);
    const Text words = Text::from_string("foo_bar  baz.qux 書き込みを行う");
    LAPILLI_CHECK_EQ(editor::next_word(words, 0), std::size_t{7});
    LAPILLI_CHECK_EQ(editor::next_word(words, 7), std::size_t{12});
    LAPILLI_CHECK_EQ(editor::previous_word(words, 12), std::size_t{9});
    LAPILLI_CHECK(editor::word_at(words, 3) == (Selection{0, 7}));
    const std::size_t japanese = words.str().find("書");
    LAPILLI_CHECK(words.slice(japanese, editor::next_word(words, japanese)) == "書き");
}
