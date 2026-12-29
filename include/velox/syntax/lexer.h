// Domain: syntax
// 簡易レキサー。言語ごとの決まりの表だけで、見えている範囲をすぐに色付けする。
#pragma once
#include "velox/syntax/token.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace velox::syntax {

/// 言語の字句の決まり。設定ファイルからも足せる。
struct LexerRules {
    std::vector<std::string> line_comments; // "//" など
    std::vector<std::pair<std::string, std::string>> block_comments;
    std::string quotes = "\"'"; // 文字列を囲む文字。1 行で終わる
    std::vector<std::pair<std::string, std::string>>
        long_strings;                                    // 複数行にまたがる文字列 (""" など)
    bool raw_strings = false;                            // C++ の R"x( )x"
    bool preprocessor = false;                           // 行頭の # の指令
    std::vector<std::string> keywords, types, constants; // 名前の順
    bool uppercase_types = false;                        // 大文字で始まる名前を型とみなす
    bool operator==(const LexerRules&) const = default;
};
/// 並べ替えて、語を引けるようにする。
[[nodiscard]] LexerRules prepared(LexerRules rules);

/// 行の始まりでの、字句の状態。複数行にまたがるものの中にいるか。
struct LexState {
    enum class Inside : std::uint8_t { None, Block, Long, Raw, Quoted, Directive };
    Inside inside = Inside::None;
    std::uint8_t which = 0; // block_comments か long_strings の番号。Quoted では囲む文字
    bool directive = false; // Quoted が終わると、指令の行に戻る
    std::string delimiter;  // Raw の終わり ( )x" )
    bool operator==(const LexState&) const = default;
};

/// bytes を先頭から読み、役割を out に足す (位置には base を足す)。state
/// は読み終わった所の状態になる。 bytes は行の始まりから始まり、行の終わり (か本文の終わり)
/// で終わること。out が null なら状態だけを進める。
void lex(std::string_view bytes, const LexerRules& rules, LexState& state, std::size_t base,
         std::vector<Span>* out);

} // namespace velox::syntax
