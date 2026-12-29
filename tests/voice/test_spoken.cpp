// Domain: voice
#include "velox/voice/spoken.h"

#include <lapilli/test/check.hpp>

#include <optional>
#include <string_view>
#include <vector>

using namespace velox::voice;
using Kind = Order::Kind;

LAPILLI_TEST("話した記号を、コードの形にする") {
    LAPILLI_CHECK(to_code("int x イコール 10 セミコロン") == "int x = 10;");
    LAPILLI_CHECK(to_code("int main かっこ かっこ閉じ 波かっこ 改行 return 0 セミコロン 改行 "
                          "波かっこ閉じ") == "int main() {\nreturn 0;\n}");
    // かなの種類、漢字、句読点、全角の違いを問わない。
    LAPILLI_CHECK(to_code("ｆｏｏカッコ、ａカンマｂ、括弧閉じセミコロン。") == "foo(a, b);");
    LAPILLI_CHECK(to_code("std コロンコロン vector 山かっこ int 山かっこ閉じ v") ==
                  "std::vector<int> v");
    LAPILLI_CHECK(to_code("a イコールイコール b アンドアンド c") == "a == b && c");
    LAPILLI_CHECK(to_code("i プラスプラス セミコロン") == "i++;");
    LAPILLI_CHECK(to_code("p アロー next ドット value") == "p->next.value");
    LAPILLI_CHECK(to_code("return スペース x") == "return x");
    LAPILLI_CHECK(to_code("x (a, b)") == "x (a, b)");
    LAPILLI_CHECK(to_code("").empty());
    // 利用者の言葉は、決まっている言葉より優先する。
    const std::vector<Word> words{{"標準出力", "std::cout << "}, {"かっこ", "<"}};
    LAPILLI_CHECK(to_code("標準出力 x", words) == "std::cout << x");
    LAPILLI_CHECK(to_code("a かっこ b", words) == "a<b");
}

LAPILLI_TEST("音の説明だけの結果は捨てる") {
    LAPILLI_CHECK(cleaned("  こんにちは。 ") == "こんにちは。");
    LAPILLI_CHECK(cleaned("[音楽]").empty());
    LAPILLI_CHECK(cleaned("（拍手）").empty());
    LAPILLI_CHECK(cleaned("♪〜").empty());
    LAPILLI_CHECK(cleaned("(a) と (b)") == "(a) と (b)");
}

LAPILLI_TEST("先頭の言葉から指示を読み取る") {
    // 口述の途中では、区切って言ったものだけを指示にする。
    LAPILLI_CHECK(parse_order("検索、vector", false).kind == Kind::Find);
    LAPILLI_CHECK(parse_order("検索、vector", false).rest == "vector");
    LAPILLI_CHECK(parse_order("検索の結果を返す", false).kind == Kind::None);
    LAPILLI_CHECK(parse_order("検索", false).kind == Kind::None);
    LAPILLI_CHECK(parse_order("AI、この関数を短くして。", false).kind == Kind::Ask);
    LAPILLI_CHECK(parse_order("AI、この関数を短くして。", false).rest == "この関数を短くして。");
    LAPILLI_CHECK(parse_order("AIの話", false).kind == Kind::None);
    LAPILLI_CHECK(parse_order("保存", false).kind == Kind::None);
    // 指示として聞いたものは、区切らなくてよい。
    LAPILLI_CHECK(parse_order("検索 vector。", true).rest == "vector");
    LAPILLI_CHECK(parse_order("検索して vector", true).rest == "vector");
    LAPILLI_CHECK(parse_order("プロジェクト検索 main", true).kind == Kind::FindInProject);
    LAPILLI_CHECK(parse_order("全体検索、main。", true).rest == "main");
    LAPILLI_CHECK(parse_order("AIにこれを説明して", true).kind == Kind::Ask);
    LAPILLI_CHECK(parse_order("AIにこれを説明して", true).rest == "これを説明して");
    LAPILLI_CHECK(parse_order("AIR", true).kind == Kind::Other);
    LAPILLI_CHECK(parse_order("１２０行目。", true).kind == Kind::GoToLine);
    LAPILLI_CHECK(parse_order("１２０行目。", true).rest == "120");
    LAPILLI_CHECK(parse_order("保存。", true).kind == Kind::Other);
    LAPILLI_CHECK(parse_order("保存。", true).rest == "保存");
    LAPILLI_CHECK(parse_order("。", true).kind == Kind::None);
}

LAPILLI_TEST("言った名前から操作を選ぶ") {
    const std::vector<std::string_view> titles{"保存", "名前を付けて保存", "Markdown のプレビュー",
                                               "テーマ: ダーク", "声で操作を頼む (押している間)"};
    LAPILLI_CHECK(match_title("保存して。", titles) == 0U);
    LAPILLI_CHECK(match_title("名前をつけて保存", titles) ==
                  std::nullopt); // 漢字の違いは一覧に任せる
    LAPILLI_CHECK(match_title("プレビューを開いて", titles) == 2U);
    LAPILLI_CHECK(match_title("テーマ、ダーク", titles) == 3U);
    LAPILLI_CHECK(match_title("声で操作を頼む", titles) == 4U);
    LAPILLI_CHECK(match_title("無い操作", titles) == std::nullopt);
    LAPILLI_CHECK(named("プレビューを開く。") == "プレビュー");
}

LAPILLI_TEST("言い方の違いを無視して比べる") {
    LAPILLI_CHECK(folded("テーマ: ダーク") == folded("てーま、だーく"));
    LAPILLI_CHECK(folded("AI の ＡＰＩ") == "aiのapi");
}
