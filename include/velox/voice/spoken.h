// Domain: voice
// 話した言葉を、コードの記号や、エディタへの指示に直す。
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace velox::voice {

/// 話した言葉と、入れる文字。文字の前後の空白は、隣の文字との間を空けることを表す。
struct Word {
    std::string said;
    std::string typed;
    bool operator==(const Word&) const = default;
};
[[nodiscard]] std::span<const Word> known_words();

/// 認識した文字から、音の説明 ([音楽] など) と、前後の空白を除く。
[[nodiscard]] std::string cleaned(std::string_view heard);

/// 話した言葉をコードにする。words を先に、次に known_words を使う。
[[nodiscard]] std::string to_code(std::string_view said, std::span<const Word> words = {});

/// 認識に、記号の言葉が出てくることを伝える文。
[[nodiscard]] std::string code_hint();

struct Order {
    enum class Kind : std::uint8_t { None, Find, FindInProject, Ask, GoToLine, Other };
    Kind kind = Kind::None;
    std::string rest; // 探す言葉、AI への頼み、行の番号、操作の名前
};
/// 先頭の言葉から指示を読み取る。asked が false のときは口述の途中なので、「検索、」のように
/// 区切って言ったものだけを指示とし、ほかは None にする。
[[nodiscard]] Order parse_order(std::string_view said, bool asked);

/// 言った操作の名前から「を開いて」などを除いた形。
[[nodiscard]] std::string named(std::string_view said);
/// titles のうち、言った名前に当たるものの番号。1 つに決まらなければ空。
[[nodiscard]] std::optional<std::size_t> match_title(std::string_view said,
                                                     std::span<const std::string_view> titles);

/// 言い方の違い (かなの種類、句読点、空白、大文字) を無視して比べるための形。
[[nodiscard]] std::string folded(std::string_view text);

} // namespace velox::voice
