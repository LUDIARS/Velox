// Domain: syntax
#include "velox/syntax/tree.h"

#include "cpp_query.h"
#include "velox/base/log.h"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>

extern "C" const TSLanguage* tree_sitter_cpp(void);

namespace velox::syntax {
namespace {

constexpr std::size_t kLargest = std::numeric_limits<std::uint32_t>::max() / 2;

struct ParserDelete {
    void operator()(TSParser* parser) const noexcept { ts_parser_delete(parser); }
};
struct QueryDelete {
    void operator()(TSQuery* query) const noexcept { ts_query_delete(query); }
};
struct CursorDelete {
    void operator()(TSQueryCursor* cursor) const noexcept { ts_query_cursor_delete(cursor); }
};
struct TreeDelete {
    void operator()(TSTree* tree) const noexcept { ts_tree_delete(tree); }
};
using OwnedTree = std::unique_ptr<TSTree, TreeDelete>;

/// 名前の役割を決める前の、問い合わせでの種類。
enum class Kind : std::uint8_t { Name, Property, Type, Namespace, Constant, Function };
constexpr std::pair<std::string_view, Kind> kKinds[] = {
    {"name", Kind::Name},           {"property", Kind::Property}, {"type", Kind::Type},
    {"namespace", Kind::Namespace}, {"constant", Kind::Constant}, {"function", Kind::Function}};

bool upper(char c) noexcept { return c >= 'A' && c <= 'Z'; }
/// マクロや定数の書き方 (MAX_SIZE)。
bool all_upper(std::string_view name) noexcept {
    return name.size() > 1 && std::ranges::any_of(name, upper) &&
           std::ranges::none_of(name, [](char c) { return c >= 'a' && c <= 'z'; });
}

Role role_of(Kind kind, std::string_view name) noexcept {
    switch (kind) {
        case Kind::Name: return all_upper(name) ? Role::Constant : Role::Plain;
        case Kind::Property: return Role::Property;
        case Kind::Type: return Role::Type;
        // Foo::bar の Foo は、名前空間と型のどちらかを構文だけでは決められない。書き方で分ける。
        case Kind::Namespace:
            return !name.empty() && upper(name.front()) ? Role::Type : Role::Namespace;
        case Kind::Constant: return Role::Constant;
        case Kind::Function: return Role::Function;
    }
    return Role::Plain;
}

const char* read(void* payload, std::uint32_t at, TSPoint /*position*/, std::uint32_t* length) {
    const auto chunk = static_cast<const text::Text*>(payload)->chunk_at(at);
    *length = static_cast<std::uint32_t>(std::min<std::size_t>(chunk.size(), 1U << 20U));
    return chunk.data();
}

std::uint32_t narrow(std::size_t value) noexcept { return static_cast<std::uint32_t>(value); }

TSPoint point(const text::Text& text, std::size_t at) {
    const std::size_t line = text.line_of(at);
    return {narrow(line), narrow(at - text.line_start(line))};
}

struct Job {
    text::Text text;
    base::CancelFlag cancel;
};

} // namespace

struct Grammar::Impl {
    const TSLanguage* language = nullptr;
    std::unique_ptr<TSQuery, QueryDelete> query;
    std::vector<Kind> kinds; // 問い合わせの名前の番号から

    [[nodiscard]] Tree run(const TSTree* before, const text::Text& text,
                           const std::optional<TSRange>& range,
                           const base::CancelFlag& cancel) const {
        const std::unique_ptr<TSParser, ParserDelete> parser(ts_parser_new());
        if (!ts_parser_set_language(parser.get(), language)) return nullptr;
        if (range && !ts_parser_set_included_ranges(parser.get(), &*range, 1)) return nullptr;
        Job job{text, cancel};
        const TSInput input{&job.text, read, TSInputEncodingUTF8, nullptr};
        const TSParseOptions options{
            &job, [](TSParseState* state) {
                return static_cast<Job*>(state->payload)->cancel.cancelled();
            }};
        OwnedTree tree(ts_parser_parse_with_options(parser.get(), before, input, options));
        return Tree(std::move(tree));
    }
};

Grammar::Grammar(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Grammar::~Grammar() = default;

const Grammar* Grammar::find(std::string_view name) {
    if (name != "C++") return nullptr;
    static const std::unique_ptr<const Grammar> cpp = []() -> std::unique_ptr<const Grammar> {
        auto impl = std::make_unique<Impl>();
        impl->language = tree_sitter_cpp();
        std::uint32_t at = 0;
        TSQueryError error = TSQueryErrorNone;
        impl->query.reset(
            ts_query_new(impl->language, kCppNames.data(), narrow(kCppNames.size()), &at, &error));
        if (!impl->query) {
            base::log_error("C++ の問い合わせが読めません: " + std::to_string(at) + " 文字目");
            return nullptr;
        }
        for (std::uint32_t i = 0; i < ts_query_capture_count(impl->query.get()); ++i) {
            std::uint32_t length = 0;
            const char* const text = ts_query_capture_name_for_id(impl->query.get(), i, &length);
            const auto* const known = std::ranges::find(kKinds, std::string_view(text, length),
                                                        &std::pair<std::string_view, Kind>::first);
            impl->kinds.push_back(known == std::end(kKinds) ? Kind::Name : known->second);
        }
        return std::make_unique<const Grammar>(std::move(impl));
    }();
    return cpp.get();
}

Tree Grammar::parse(const text::Text& text, const base::CancelFlag& cancel) const {
    return text.size() > kLargest ? nullptr : impl_->run(nullptr, text, std::nullopt, cancel);
}

Tree Grammar::update(const Tree& before, const text::Text& old, const text::Text& text,
                     const editor::Change& change, const base::CancelFlag& cancel) const {
    if (text.size() > kLargest) return nullptr;
    const OwnedTree edited(ts_tree_copy(before.get()));
    const TSInputEdit edit{narrow(change.begin),       narrow(change.old_end),
                           narrow(change.new_end),     point(old, change.begin),
                           point(old, change.old_end), point(text, change.new_end)};
    ts_tree_edit(edited.get(), &edit);
    return impl_->run(edited.get(), text, std::nullopt, cancel);
}

Tree Grammar::parse_window(const text::Text& text, const Window& window,
                           const base::CancelFlag& cancel) const {
    if (text.size() > kLargest || window.begin >= window.end) return nullptr;
    constexpr auto kMost = std::numeric_limits<std::uint32_t>::max();
    const TSRange range{{0, 0}, {kMost, kMost}, narrow(window.begin), narrow(window.end)};
    return impl_->run(nullptr, text, range, cancel);
}

std::vector<Span> Grammar::names(const Tree& tree, const text::Text& text,
                                 const Window& window) const {
    std::vector<Span> out;
    if (!tree) return out;
    const OwnedTree copy(ts_tree_copy(tree.get()));
    const std::unique_ptr<TSQueryCursor, CursorDelete> cursor(ts_query_cursor_new());
    ts_query_cursor_set_byte_range(cursor.get(), narrow(window.begin), narrow(window.end));
    ts_query_cursor_exec(cursor.get(), impl_->query.get(), ts_tree_root_node(copy.get()));

    struct Found {
        std::uint32_t begin, end;
        std::uint16_t pattern;
        Kind kind;
    };
    std::vector<Found> found;
    TSQueryMatch match;
    while (ts_query_cursor_next_match(cursor.get(), &match))
        for (std::uint16_t i = 0; i < match.capture_count; ++i) {
            const auto& capture = match.captures[i];
            const std::uint32_t begin = ts_node_start_byte(capture.node);
            const std::uint32_t end = ts_node_end_byte(capture.node);
            if (begin < end && end > window.begin && begin < window.end)
                found.push_back({begin, end, match.pattern_index, impl_->kinds[capture.index]});
        }
    // 同じ所に重なったら、後ろに書いた決まりを使う。
    std::ranges::sort(found, [](const Found& a, const Found& b) {
        return std::pair(a.begin, b.pattern) < std::pair(b.begin, a.pattern);
    });
    std::size_t covered = 0;
    std::string scratch;
    for (const auto& item : found) {
        if (item.begin < covered) continue;
        covered = item.end;
        const Role role = role_of(item.kind, text.view(item.begin, item.end, scratch));
        if (role != Role::Plain) out.push_back({item.begin, item.end, role});
    }
    return out;
}

} // namespace velox::syntax
