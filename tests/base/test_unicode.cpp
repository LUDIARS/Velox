// Domain: foundation
#include "velox/base/newline.h"
#include "velox/base/unicode.h"

#include <lapilli/test/check.hpp>

#include <algorithm>
#include <random>

using namespace velox::base;

LAPILLI_TEST("改行の探索は 1 バイトずつ調べた結果と一致する") {
    std::mt19937 random(7);
    for (int round = 0; round < 300; ++round) {
        std::string text(random() % 9000, 'x');
        for (auto& c : text) {
            if (random() % 23 == 0) c = '\n';
        }
        const std::string_view view =
            std::string_view(text).substr(std::min<std::size_t>(text.size(), random() % 40));
        std::size_t count = 0;
        for (std::size_t i = 0; i < view.size(); ++i) {
            if (view[i] != '\n') continue;
            if (count % 7 == 0) LAPILLI_CHECK_EQ(find_nth_newline(view, count), i);
            ++count;
        }
        LAPILLI_CHECK_EQ(count_newlines(view), count);
        LAPILLI_CHECK_EQ(find_nth_newline(view, count), kNotFound);
        LAPILLI_CHECK_EQ(find_newline(view), view.find('\n'));
        LAPILLI_CHECK_EQ(find_last_newline(view), view.rfind('\n'));
    }
}

LAPILLI_TEST("UTF-8 を読み書きし、不正なバイトは 1 バイトずつ置き換える") {
    for (const char32_t value : {U'a', U'é', U'日', U'😀', U'\u07FF', U'\u0800', U'\U0010FFFF'}) {
        std::string bytes;
        append_utf8(bytes, value);
        const auto decoded = decode_utf8(bytes);
        LAPILLI_CHECK(decoded.valid && decoded.value == value && decoded.length == bytes.size());
        LAPILLI_CHECK_EQ(find_invalid_utf8(bytes), std::string_view::npos);
    }
    for (const std::string_view bad :
         {"\xC0\x80", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xE3\x81", "\x80", "\xFF"}) {
        LAPILLI_CHECK(!decode_utf8(bad).valid);
        LAPILLI_CHECK_EQ(find_invalid_utf8(bad), std::size_t{0});
    }
    LAPILLI_CHECK(to_utf32("a\xFF"
                           "日") == U"a\uFFFD日");
    LAPILLI_CHECK_EQ(find_invalid_utf8(std::string(100, 'a') + "日本\xE3"
                                                               "b"),
                     std::size_t{106});
    LAPILLI_CHECK_EQ(floor_boundary("あい", 4), std::size_t{3});
    LAPILLI_CHECK_EQ(floor_boundary("あい", 3), std::size_t{3});
}

LAPILLI_TEST("全角は 2 桁、結合文字は 0 桁") {
    LAPILLI_CHECK_EQ(cell_width(U'a'), 1);
    LAPILLI_CHECK_EQ(cell_width(U'日'), 2);
    LAPILLI_CHECK_EQ(cell_width(U'ｱ'), 1);
    LAPILLI_CHECK_EQ(cell_width(U'！'), 2);
    LAPILLI_CHECK_EQ(cell_width(U'😀'), 2);
    LAPILLI_CHECK_EQ(cell_width(U'\u3099'), 0);
    LAPILLI_CHECK_EQ(cell_width(U'\u200D'), 0);
    LAPILLI_CHECK(classify(U'漢') == CharClass::Han && classify(U'か') == CharClass::Hiragana);
    LAPILLI_CHECK(classify(U'、') == CharClass::Punctuation && classify(U'_') == CharClass::Word);
}
