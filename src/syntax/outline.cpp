// Domain: syntax
// C++ の構文木から定義を取り出す。
#include "velox/syntax/outline.h"

#include <tree_sitter/api.h>

#include <algorithm>
#include <array>
#include <utility>

namespace velox::syntax {
namespace {

class CursorOwner {
public:
    explicit CursorOwner(TSNode node) : cursor(ts_tree_cursor_new(node)) {}
    ~CursorOwner() { ts_tree_cursor_delete(&cursor); }
    CursorOwner(const CursorOwner&) = delete;
    CursorOwner& operator=(const CursorOwner&) = delete;
    TSTreeCursor cursor;
};

std::string_view type_of(TSNode node) noexcept { return ts_node_type(node); }
TSNode field(TSNode node, std::string_view name) noexcept {
    return ts_node_child_by_field_name(node, name.data(), static_cast<std::uint32_t>(name.size()));
}
template <std::size_t N>
bool any(std::string_view type, const std::array<std::string_view, N>& of) {
    return std::ranges::find(of, type) != of.end();
}

/// 中をそのまま見に行く節。
constexpr std::array<std::string_view, 14> kTransparent{
    "translation_unit",      "declaration_list",  "field_declaration_list", "template_declaration",
    "linkage_specification", "preproc_if",        "preproc_ifdef",          "preproc_else",
    "preproc_elif",          "preproc_elifdef",   "export_declaration",     "ERROR",
    "enumerator_list",       "friend_declaration"};
constexpr std::array<std::string_view, 4> kTypes{"class_specifier", "struct_specifier",
                                                 "union_specifier", "enum_specifier"};
constexpr int kDeepest = 200;

class Walk {
public:
    Walk(const text::Text& text, Outline& out) : text_(text), out_(out) {}

    void visit(TSNode node, const std::string& scope, bool in_type, int depth) {
        if (depth > kDeepest) return;
        CursorOwner owner(node);
        TSTreeCursor& cursor = owner.cursor;
        if (!ts_tree_cursor_goto_first_child(&cursor)) return;
        do {
            const TSNode child = ts_tree_cursor_current_node(&cursor);
            if (ts_node_is_named(child)) one(child, scope, in_type, depth);
        } while (ts_tree_cursor_goto_next_sibling(&cursor));
    }

private:
    [[nodiscard]] std::string bytes(TSNode node) const {
        return text_.slice(ts_node_start_byte(node), ts_node_end_byte(node));
    }
    static std::string joined(const std::string& scope, const std::string& name) {
        return scope.empty() ? name : name.empty() ? scope : scope + "::" + name;
    }
    void add(TSNode name, const std::string& scope, SymbolKind kind, bool definition = true) {
        if (ts_node_is_null(name) || ts_node_start_byte(name) == ts_node_end_byte(name)) return;
        const TSPoint at = ts_node_start_point(name);
        out_.add(scope, bytes(name),
                 {.line = at.row, .column = at.column, .kind = kind, .definition = definition});
    }

    struct Declared {
        TSNode name{};
        std::string scope; // 名前に付いていた外側の名前
        bool function = false;
        bool found = false;
    };
    /// ポインターや参照や引数の並びを外して、宣言している名前にたどり着く。
    [[nodiscard]] Declared declared(TSNode node, std::string scope) const {
        Declared out{.name = {}, .scope = std::move(scope)};
        for (int step = 0; step < 32 && !ts_node_is_null(node); ++step) {
            const auto type = type_of(node);
            constexpr std::array<std::string_view, 6> kNames{"identifier",      "field_identifier",
                                                             "type_identifier", "destructor_name",
                                                             "operator_name",   "operator_cast"};
            if (any(type, kNames)) {
                out.name = node;
                out.found = true;
                return out;
            }
            if (type == "function_declarator") out.function = true;
            if (type == "qualified_identifier") {
                const TSNode outer = field(node, "scope");
                if (!ts_node_is_null(outer)) out.scope = joined(out.scope, bytes(outer));
                node = field(node, "name");
            } else if (type == "template_function" || type == "template_method") {
                node = field(node, "name");
            } else {
                const TSNode inner = field(node, "declarator");
                node = ts_node_is_null(inner) ? ts_node_named_child(node, 0) : inner;
            }
        }
        return out;
    }

    /// 1 つの宣言の中の、カンマで並んだ名前。
    void declarators(TSNode node, const std::string& scope, bool in_type) {
        CursorOwner owner(node);
        TSTreeCursor& cursor = owner.cursor;
        if (!ts_tree_cursor_goto_first_child(&cursor)) return;
        do {
            const char* const name = ts_tree_cursor_current_field_name(&cursor);
            if (name == nullptr || std::string_view(name) != "declarator") continue;
            const auto item = declared(ts_tree_cursor_current_node(&cursor), scope);
            if (!item.found) continue;
            if (item.function)
                add(item.name, item.scope, SymbolKind::Function, false);
            else
                add(item.name, item.scope, in_type ? SymbolKind::Field : SymbolKind::Variable);
        } while (ts_tree_cursor_goto_next_sibling(&cursor));
    }

    void type(TSNode node, const std::string& scope, int depth) {
        const TSNode body = field(node, "body");
        const TSNode name = field(node, "name");
        if (ts_node_is_null(body)) return; // 前方宣言や、型として使っているだけの所
        std::string inside = scope;
        if (!ts_node_is_null(name)) {
            const auto item = declared(name, scope);
            // 特殊化 (template <> struct hash<Foo>) では、型の引数を外した名前を使う。
            const TSNode plain = item.found ? item.name : field(name, "name");
            add(plain, item.scope, SymbolKind::Type);
            if (!ts_node_is_null(plain)) inside = joined(item.scope, bytes(plain));
        }
        visit(body, inside, true, depth + 1);
    }

    void one(TSNode node, const std::string& scope, bool in_type, int depth) {
        const auto kind = type_of(node);
        if (any(kind, kTransparent)) {
            visit(node, scope, in_type, depth + 1);
        } else if (any(kind, kTypes)) {
            type(node, scope, depth);
        } else if (kind == "function_definition") {
            const auto item = declared(field(node, "declarator"), scope);
            if (item.found) add(item.name, item.scope, SymbolKind::Function);
        } else if (kind == "declaration" || kind == "field_declaration" ||
                   kind == "type_definition") {
            // struct A { ... } a; のような、宣言の中の型の定義。
            if (const TSNode inner = field(node, "type");
                !ts_node_is_null(inner) && any(type_of(inner), kTypes))
                type(inner, scope, depth);
            if (kind == "type_definition") {
                const auto item = declared(field(node, "declarator"), scope);
                if (item.found) add(item.name, item.scope, SymbolKind::Type);
            } else {
                declarators(node, scope, in_type);
            }
        } else if (kind == "namespace_definition") {
            const TSNode name = field(node, "name");
            std::string inside = scope;
            if (!ts_node_is_null(name)) {
                add(name, scope, SymbolKind::Namespace);
                inside = joined(scope, bytes(name));
            }
            if (const TSNode body = field(node, "body"); !ts_node_is_null(body))
                visit(body, inside, false, depth + 1);
        } else if (kind == "alias_declaration" || kind == "concept_definition") {
            add(field(node, "name"), scope, SymbolKind::Type);
        } else if (kind == "enumerator") {
            add(field(node, "name"), scope, SymbolKind::Constant);
        } else if (kind == "preproc_def" || kind == "preproc_function_def") {
            add(field(node, "name"), {}, SymbolKind::Macro);
        } else if (kind == "preproc_include") {
            const TSNode path = field(node, "path");
            if (ts_node_is_null(path)) return;
            const std::string quoted = bytes(path);
            if (quoted.size() > 2) out_.includes.push_back(quoted.substr(1, quoted.size() - 2));
        }
    }

    const text::Text& text_;
    Outline& out_;
};

} // namespace

std::string_view to_string(SymbolKind kind) noexcept {
    switch (kind) {
        case SymbolKind::Function: return "関数";
        case SymbolKind::Type: return "型";
        case SymbolKind::Variable: return "変数";
        case SymbolKind::Constant: return "定数";
        case SymbolKind::Macro: return "マクロ";
        case SymbolKind::Namespace: return "名前空間";
        case SymbolKind::Field: return "メンバー";
    }
    return "";
}

void Outline::add(std::string_view scope, std::string_view name, Symbol symbol) {
    // 長さは 32 ビットで持つ。深い入れ子ばかりのファイルでも、ここで止めて収まるようにする。
    constexpr std::size_t kMostBytes = std::size_t{64} << 20;
    if (bytes.size() + scope.size() + name.size() > kMostBytes) return;
    // 同じ型の中では外側の名前が続くので、直前のものを使い回す。
    const bool same = !symbols.empty() && this->scope(symbols.back()) == scope;
    symbol.scope_at = same ? symbols.back().scope_at : static_cast<std::uint32_t>(bytes.size());
    symbol.scope_size = static_cast<std::uint32_t>(scope.size());
    if (!same) bytes += scope;
    symbol.name_at = static_cast<std::uint32_t>(bytes.size());
    symbol.name_size = static_cast<std::uint32_t>(name.size());
    bytes += name;
    symbols.push_back(symbol);
}

Outline outline(const Grammar& grammar, const text::Text& text, const base::CancelFlag& cancel) {
    Outline out;
    const Tree tree = grammar.parse(text, cancel);
    if (tree) Walk(text, out).visit(ts_tree_root_node(tree.get()), {}, false, 0);
    return out;
}

} // namespace velox::syntax
