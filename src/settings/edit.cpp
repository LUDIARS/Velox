// Domain: settings
#include "velox/settings/edit.h"

#include <algorithm>
#include <optional>

#define TOML_EXCEPTIONS 0
#include <toml++/toml.hpp>

namespace velox::settings {
namespace {

constexpr std::string_view kBlank = " \t";

std::string_view trimmed(std::string_view text) {
    const std::size_t begin = text.find_first_not_of(kBlank);
    if (begin == std::string_view::npos) return {};
    return text.substr(begin, text.find_last_not_of(" \t\r") - begin + 1);
}

/// "[name]" の行なら name。後ろの説明は読み飛ばす。
std::optional<std::string_view> header_of(std::string_view line) {
    line = trimmed(line);
    if (!line.starts_with('[')) return std::nullopt;
    const std::size_t end = line.find(']');
    if (end == std::string_view::npos || line.starts_with("[[")) return std::string_view{};
    return trimmed(line.substr(1, end - 1));
}

struct Value {
    std::size_t begin = 0, end = 0; // 行の中の、値の場所
};
/// "key = 値 # 説明" の行なら、値の場所。
std::optional<Value> value_of(std::string_view line, std::string_view key) {
    const std::size_t equal = line.find('=');
    if (equal == std::string_view::npos || trimmed(line.substr(0, equal)) != key)
        return std::nullopt;
    const std::size_t begin = std::min(line.find_first_not_of(kBlank, equal + 1), line.size());
    char quote = 0;
    std::size_t end = begin;
    for (std::size_t i = begin; i < line.size() && line[i] != '\r'; ++i) {
        const char c = line[i];
        if (quote != 0) {
            if (c == '\\' && quote == '"')
                ++i;
            else if (c == quote)
                quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '#') {
            break;
        }
        if (c != ' ' && c != '\t') end = std::min(i + 1, line.size());
    }
    return Value{begin, end};
}

/// table の key を除いた中身。書き換えで変わってよいのは、ここに入らない所だけ。
toml::table without(toml::table root, std::string_view table, std::string_view key) {
    if (auto* const inner = root[table].as_table()) {
        inner->erase(key);
        if (inner->empty()) root.erase(table);
    }
    return root;
}

} // namespace

std::string_view to_string(EditError error) noexcept {
    return error == EditError::Unreadable
               ? "設定ファイルの書き方に誤りがあります"
               : "設定ファイルの書き方が複雑なので、手で書き換えてください";
}

std::expected<std::string, EditError> set_value(std::string_view source, std::string_view table,
                                                std::string_view key, std::string_view value) {
    const auto before = toml::parse(source);
    if (!before) return std::unexpected(EditError::Unreadable);
    const std::string_view line_break = source.contains("\r\n") ? "\r\n" : "\n";
    const std::string entry = std::string(key) + " = " + std::string(value);

    std::string out;
    bool done = false;
    bool inside = false;
    std::size_t insert_at = std::string::npos; // [table] のすぐ下
    for (std::size_t at = 0; at < source.size();) {
        const std::size_t next = std::min(source.find('\n', at), source.size() - 1) + 1;
        const std::string_view line = source.substr(at, next - at);
        at = next;
        const std::string_view content = line.substr(0, line.find('\n'));
        if (const auto header = header_of(content)) inside = *header == table;
        const auto found = inside && !done ? value_of(content, key) : std::nullopt;
        if (found) {
            out.append(line.substr(0, found->begin)).append(value).append(line.substr(found->end));
            done = true;
        } else {
            out.append(line);
        }
        if (inside && insert_at == std::string::npos) {
            if (!out.ends_with('\n')) out.append(line_break);
            insert_at = out.size();
        }
    }
    if (!done && insert_at != std::string::npos) {
        out.insert(insert_at, entry + std::string(line_break));
    } else if (!done) {
        if (!out.empty() && !out.ends_with('\n')) out.append(line_break);
        if (!out.empty()) out.append(line_break);
        out.append("[").append(table).append("]").append(line_break);
        out.append(entry).append(line_break);
    }

    // 複数行の文字列の中などを書き換えていないかは、読み直して確かめる。
    const auto after = toml::parse(out);
    const auto wanted = toml::parse(entry);
    if (!after || !wanted) return std::unexpected(EditError::Unsupported);
    const auto* const written = after.table()[table][key].node();
    const auto* const expected = wanted.table()[key].node();
    if (written == nullptr || expected == nullptr) return std::unexpected(EditError::Unsupported);
    toml::table one;
    toml::table other;
    one.insert("value", *written);
    other.insert("value", *expected);
    if (one != other || without(before.table(), table, key) != without(after.table(), table, key)) {
        return std::unexpected(EditError::Unsupported);
    }
    return out;
}

} // namespace velox::settings
