// Domain: syntax
// ファイルの中で定義しているものの一覧。構文木から取り出し、プロジェクトの索引とファイル内の移動に使う。
#pragma once
#include "velox/syntax/tree.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace velox::syntax {

enum class SymbolKind : std::uint8_t {
    Function,
    Type,
    Variable,
    Constant,
    Macro,
    Namespace,
    Field
};
/// 画面に出す短い名前。
[[nodiscard]] std::string_view to_string(SymbolKind kind) noexcept;

struct Symbol {
    std::uint32_t name_at = 0, name_size = 0;   // Outline::bytes の中
    std::uint32_t scope_at = 0, scope_size = 0; // 外側の名前。"app::Reader" など
    std::uint32_t line = 0;                     // 0 始まり
    std::uint32_t column = 0;                   // 行の始まりからのバイト数
    SymbolKind kind = SymbolKind::Function;
    bool definition = true; // false なら、中身がほかの所にある宣言
    bool operator==(const Symbol&) const = default;
};

struct Outline {
    std::string bytes;                 // 名前をまとめて置く。小さな文字列を大量に作らないため
    std::vector<Symbol> symbols;       // 位置の順
    std::vector<std::string> includes; // 取り込むファイル。"..." と <...> の中身
    [[nodiscard]] std::string_view name(const Symbol& symbol) const noexcept {
        return std::string_view(bytes).substr(symbol.name_at, symbol.name_size);
    }
    [[nodiscard]] std::string_view scope(const Symbol& symbol) const noexcept {
        return std::string_view(bytes).substr(symbol.scope_at, symbol.scope_size);
    }
    void add(std::string_view scope, std::string_view name, Symbol symbol);
    bool operator==(const Outline&) const = default;
};

/// text の中の定義。関数の中の変数などは入れない。打ち切ったら空。
[[nodiscard]] Outline outline(const Grammar& grammar, const text::Text& text,
                              const base::CancelFlag& cancel);

} // namespace velox::syntax
