// Domain: syntax
// 色付けの役割の名前。テーマが役割ごとに色を決める。
#pragma once
#include <cstddef>
#include <cstdint>

namespace velox::syntax {

enum class Role : std::uint8_t {
    Plain,
    Comment,
    Keyword,
    Type,
    Function,
    String,
    Number,
    Constant,
    Preprocessor,
    Property,
    Namespace,
};
/// 本文の [begin, end) の役割。Plain の所には置かない。
struct Span {
    std::size_t begin = 0;
    std::size_t end = 0;
    Role role = Role::Plain;
    bool guessed = false; // 名前の見た目からの推測。構文木の結果があれば使わない
    bool operator==(const Span&) const = default;
};

} // namespace velox::syntax
