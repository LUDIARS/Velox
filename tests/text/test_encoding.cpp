// Domain: text-buffer
#include "velox/base/wide.h"
#include "velox/text/encoding.h"

#include <lapilli/test/check.hpp>

using namespace velox;
using text::Encoding;

LAPILLI_TEST("文字コードを判定する") {
    LAPILLI_CHECK(text::detect_encoding("日本語") == Encoding::Utf8);
    LAPILLI_CHECK(text::detect_encoding("") == Encoding::Utf8);
    LAPILLI_CHECK(text::detect_encoding("\xEF\xBB\xBFx") == Encoding::Utf8Bom);
    LAPILLI_CHECK(text::detect_encoding("\x93\xFA\x96\x7B") == Encoding::ShiftJis);
    LAPILLI_CHECK(text::detect_encoding(std::string_view("\xFF\xFE"
                                                         "a\0",
                                                         4)) == Encoding::Utf16Le);
    LAPILLI_CHECK(text::detect_encoding(std::string(65535, 'a') + "日本") == Encoding::Utf8);
    LAPILLI_CHECK(text::detect_line_ending("a\r\nb\n") == text::LineEnding::CrLf);
    LAPILLI_CHECK(text::detect_line_ending("a\nb\r\n") == text::LineEnding::Lf);
}

LAPILLI_TEST("並列の変換は一度に変換した結果と一致し、元に戻せる") {
    base::JobPool pool(3);
    std::string utf8;
    for (int i = 0; utf8.size() < 3'500'000; ++i)
        utf8 += "行 " + std::to_string(i) + ": 日本語の表示テスト ｱｲｳ 表ソ\r\n";
    for (const auto encoding : {Encoding::ShiftJis, Encoding::Utf16Le, Encoding::Utf16Be}) {
        const auto bytes = text::encode(utf8, encoding);
        LAPILLI_CHECK(bytes.has_value());
        LAPILLI_CHECK(text::decode(*bytes, encoding) == utf8);
        LAPILLI_CHECK(text::decode_parallel(*bytes, encoding, pool, {}).value() == utf8);
    }
}

LAPILLI_TEST("読めないバイトは置き換え、表せない文字は断る") {
    LAPILLI_CHECK(text::decode("a\x81\nb\xFF", Encoding::ShiftJis) == "a\uFFFD\nb\uFFFD");
    LAPILLI_CHECK(text::encode("😀", Encoding::ShiftJis).error() ==
                  text::EncodingError::Unrepresentable);
    LAPILLI_CHECK(
        text::decode(text::encode("a😀b", Encoding::Utf16Be).value(), Encoding::Utf16Be) == "a😀b");
    // 半端な 1 バイトが残っていても、切れ目は範囲の中に収まる。
    LAPILLI_CHECK_EQ(text::safe_cut("a\xDC\xDC", Encoding::Utf16Be, 2), std::size_t{3});
    LAPILLI_CHECK(base::path_to_utf8(base::path_from_utf8("日本語/あ.txt")) == "日本語/あ.txt");
}
