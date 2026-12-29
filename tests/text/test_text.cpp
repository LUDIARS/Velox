// Domain: text-buffer
#include "velox/text/text.h"

#include <lapilli/test/check.hpp>

#include <algorithm>
#include <random>

using namespace velox;
using text::Storage;
using text::Text;

namespace {

/// 普通の文字列で同じことをした結果と突き合わせる。
void check_same(const Text& text, const std::string& expected, std::mt19937& random) {
    LAPILLI_CHECK_EQ(text.size(), expected.size());
    LAPILLI_CHECK(text.str() == expected);
    LAPILLI_CHECK(text.counted());
    LAPILLI_CHECK_EQ(text.line_count(),
                     static_cast<std::size_t>(std::ranges::count(expected, '\n')) + 1);
    for (int probe = 0; probe < 5; ++probe) {
        const std::size_t at = random() % (expected.size() + 1);
        const auto line = static_cast<std::size_t>(
            std::count(expected.begin(), expected.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
        const std::size_t begin = at == 0 ? std::string::npos : expected.rfind('\n', at - 1);
        const std::size_t end = expected.find('\n', at);
        LAPILLI_CHECK_EQ(text.line_of(at), line);
        LAPILLI_CHECK_EQ(text.line_begin(at), begin == std::string::npos ? 0 : begin + 1);
        LAPILLI_CHECK_EQ(text.line_start(line), begin == std::string::npos ? 0 : begin + 1);
        LAPILLI_CHECK_EQ(text.line_end(at), end == std::string::npos ? expected.size() : end);
    }
    LAPILLI_CHECK_EQ(text.line_start(text.line_count()), expected.size());
}

} // namespace

LAPILLI_TEST("乱数の編集を重ねても文字列と同じ中身と行になり、古い版は変わらない") {
    std::mt19937 random(20261229);
    base::JobPool pool(2);
    std::string original;
    while (original.size() < 300'000)
        original += std::string(random() % 90, 'a') + (random() % 9 ? "\n" : "\r\n");
    auto storage = std::make_shared<Storage>(original);
    Text text(storage);
    LAPILLI_CHECK(!text.counted());
    text = text.replace(10, 20, "開いた直後の編集\n");
    std::string expected = original;
    expected.replace(10, 10, "開いた直後の編集\n");
    storage->set_index(storage->count_lines(pool, {}));
    text = text.with_counts();
    check_same(text, expected, random);
    const Text old = text;
    const std::string old_expected = expected;
    for (int step = 0; step < 1500; ++step) {
        const std::size_t begin = random() % (expected.size() + 1);
        const std::size_t end =
            begin + random() % std::min<std::size_t>(expected.size() - begin + 1,
                                                     random() % 20 == 0 ? 90'000 : 8);
        std::string added(random() % (random() % 60 == 0 ? 200'000 : 6), 'b');
        for (auto& c : added) {
            if (random() % 4 == 0) c = '\n';
        }
        expected.replace(begin, end - begin, added);
        text = text.replace(begin, end, added);
        if (step % 50 == 0) check_same(text, expected, random);
    }
    check_same(text, expected, random);
    check_same(old, old_expected, random);
    const Text moved = old.rebased(std::make_shared<Storage>(original));
    LAPILLI_CHECK(moved.str() == old_expected);
}

LAPILLI_TEST("続けて入力した文字は 1 つの断片にまとまる") {
    Text text = Text::from_string("begin end");
    for (std::size_t i = 0; i < 1000; ++i) text = text.insert(6 + i, "x");
    LAPILLI_CHECK_EQ(text.size(), std::size_t{1009});
    LAPILLI_CHECK(text.piece_count() <= 3);
}

LAPILLI_TEST("インデックスは推定値から確定値へ変わる") {
    base::JobPool pool(3);
    const std::string bytes = std::string(65536, 'x') + std::string(65536 * 40, '\n');
    LAPILLI_CHECK_EQ(text::estimate_lines(bytes), std::size_t{1});
    const auto index = text::LineIndex::build(bytes, pool, {});
    LAPILLI_CHECK_EQ(index.newlines(), std::size_t{65536 * 40});
    LAPILLI_CHECK_EQ(index.count(bytes, 65530, 65536 * 3), std::size_t{65536 * 2});
    LAPILLI_CHECK_EQ(index.find_nth(bytes, 0, 65536 * 7), std::size_t{65536 * 8});
    base::CancelFlag cancel;
    cancel.cancel();
    LAPILLI_CHECK(text::LineIndex::build(bytes, pool, cancel).empty());
}
