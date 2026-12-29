// Domain: text-buffer
#include "velox/text/text.h"

#include "velox/base/newline.h"
#include "velox/base/unicode.h"

#include <lorica/contracts.hpp>

#include <algorithm>
#include <utility>

namespace velox::text {
namespace detail {

/// 断片 1 つを持つ木の節。作ったあとは変えない。優先度のヒープ (treap) で釣り合いを取る。
struct Node {
    const char* data = nullptr;
    std::size_t size = 0;
    std::size_t newlines = 0;
    std::uint32_t priority = 0;
    NodePtr left;
    NodePtr right;
    std::size_t total_size = 0;
    std::size_t total_newlines = 0;

    [[nodiscard]] std::string_view bytes() const noexcept { return {data, size}; }
};

namespace {

constexpr std::size_t kLocalScan = 65536;

std::size_t size_of(const NodePtr& node) noexcept { return node ? node->total_size : 0; }
std::size_t newlines_of(const NodePtr& node) noexcept { return node ? node->total_newlines : 0; }

struct Piece {
    const char* data = nullptr;
    std::size_t size = 0;
    std::size_t newlines = 0;
};

NodePtr make(const Piece& piece, std::uint32_t priority, NodePtr left, NodePtr right) {
    auto node = std::make_shared<Node>();
    node->data = piece.data;
    node->size = piece.size;
    node->newlines = piece.newlines;
    node->priority = priority;
    node->total_size = piece.size + size_of(left) + size_of(right);
    node->total_newlines = piece.newlines + newlines_of(left) + newlines_of(right);
    node->left = std::move(left);
    node->right = std::move(right);
    return node;
}

NodePtr with_children(const Node& node, NodePtr left, NodePtr right) {
    return make({node.data, node.size, node.newlines}, node.priority, std::move(left),
                std::move(right));
}

/// 断片の一部の改行の数。元の中身の断片はインデックスを使い、無ければ 0 と数える。
std::size_t count_part(const Storage& storage, const char* data, std::size_t size) noexcept {
    if (size == 0) return 0;
    if (!storage.owns(data)) return base::count_newlines({data, size});
    if (storage.index().empty()) return 0;
    const auto original = storage.original();
    const auto begin = static_cast<std::size_t>(data - original.data());
    return storage.index().count(original, begin, begin + size);
}

/// 断片の data[begin..] で n 番目の改行の、断片の先頭からの位置。必ずあること。
std::size_t find_in_piece(const Storage& storage, const Node& node, std::size_t n) noexcept {
    if (!storage.owns(node.data)) return base::find_nth_newline(node.bytes(), n);
    const auto original = storage.original();
    const auto begin = static_cast<std::size_t>(node.data - original.data());
    return storage.index().find_nth(original, begin, n) - begin;
}

std::pair<NodePtr, NodePtr> split(const Storage& storage, const NodePtr& node, std::size_t at,
                                  bool counted) {
    if (!node) return {};
    const std::size_t before = size_of(node->left);
    if (at <= before) {
        auto [first, second] = split(storage, node->left, at, counted);
        return {std::move(first), with_children(*node, std::move(second), node->right)};
    }
    if (at >= before + node->size) {
        auto [first, second] = split(storage, node->right, at - before - node->size, counted);
        return {with_children(*node, node->left, std::move(first)), std::move(second)};
    }
    const std::size_t cut = at - before;
    // 短い方だけを数える。
    const bool head_shorter = cut <= node->size / 2;
    const std::size_t counted_part = head_shorter
                                         ? count_part(storage, node->data, cut)
                                         : count_part(storage, node->data + cut, node->size - cut);
    const std::size_t head = !counted       ? 0
                             : head_shorter ? counted_part
                                            : node->newlines - counted_part;
    const Piece first{node->data, cut, head};
    const Piece second{node->data + cut, node->size - cut, counted ? node->newlines - head : 0};
    return {make(first, node->priority, node->left, nullptr),
            make(second, node->priority, nullptr, node->right)};
}

NodePtr merge(const NodePtr& first, const NodePtr& second) {
    if (!first) return second;
    if (!second) return first;
    if (first->priority >= second->priority)
        return with_children(*first, first->left, merge(first->right, second));
    return with_children(*second, merge(first, second->left), second->right);
}

/// 最後の断片が bytes のすぐ前で終わっていれば、その断片を伸ばした木。違えば null。
NodePtr extend_last(const Storage& storage, const NodePtr& node, std::string_view bytes) {
    if (!node) return nullptr;
    if (node->right) {
        auto right = extend_last(storage, node->right, bytes);
        return right ? with_children(*node, node->left, std::move(right)) : nullptr;
    }
    if (storage.owns(node->data) || node->data + node->size != bytes.data() ||
        node->size + bytes.size() > Storage::kMaxPiece)
        return nullptr;
    const Piece longer{node->data, node->size + bytes.size(),
                       node->newlines + base::count_newlines(bytes)};
    return make(longer, node->priority, node->left, nullptr);
}

template <std::invocable<const Node&> Fn>
NodePtr transform(const NodePtr& node, const Fn& piece_of) {
    if (!node) return nullptr;
    return make(piece_of(*node), node->priority, transform(node->left, piece_of),
                transform(node->right, piece_of));
}

std::size_t count_nodes(const NodePtr& node) noexcept {
    return node ? 1 + count_nodes(node->left) + count_nodes(node->right) : 0;
}

} // namespace
} // namespace detail

using detail::Node;
using detail::NodePtr;

Text::Text() : storage_(std::make_shared<Storage>()), counted_(true) {}

Text::Text(std::shared_ptr<Storage> storage, NodePtr root, bool counted)
    : storage_(std::move(storage)), root_(std::move(root)), counted_(counted) {}

Text::Text(std::shared_ptr<Storage> storage) : storage_(std::move(storage)) {
    const auto original = storage_->original();
    counted_ = original.empty() || !storage_->index().empty();
    if (original.empty()) return;
    const std::size_t newlines = detail::count_part(*storage_, original.data(), original.size());
    root_ = detail::make({original.data(), original.size(), newlines}, storage_->next_priority(),
                         nullptr, nullptr);
}

Text Text::from_string(std::string_view bytes) { return Text().insert(0, bytes); }

std::size_t Text::size() const noexcept { return detail::size_of(root_); }

Text Text::replace(std::size_t begin, std::size_t end, std::string_view replacement) const {
    LORICA_PRE(begin <= end && end <= size());
    auto [head, rest] = detail::split(*storage_, root_, begin, counted_);
    auto tail = begin == end ? std::move(rest)
                             : detail::split(*storage_, rest, end - begin, counted_).second;
    while (!replacement.empty()) {
        std::size_t length = std::min(replacement.size(), Storage::kMaxPiece);
        if (length < replacement.size()) length = base::floor_boundary(replacement, length);
        const auto added = storage_->append(replacement.substr(0, length));
        replacement.remove_prefix(length);
        if (auto longer = detail::extend_last(*storage_, head, added)) {
            head = std::move(longer);
        } else {
            const detail::Piece piece{added.data(), added.size(), base::count_newlines(added)};
            head = detail::merge(head,
                                 detail::make(piece, storage_->next_priority(), nullptr, nullptr));
        }
    }
    return {storage_, detail::merge(head, tail), counted_};
}

Text Text::with_counts() const {
    if (counted_ || (storage_->index().empty() && !storage_->original().empty())) return *this;
    auto root = detail::transform(root_, [this](const Node& node) {
        return detail::Piece{node.data, node.size,
                             detail::count_part(*storage_, node.data, node.size)};
    });
    return {storage_, std::move(root), true};
}

Text Text::rebased(std::shared_ptr<Storage> storage) const {
    LORICA_PRE(storage->original().size() == storage_->original().size());
    const auto before = storage_->original();
    const auto after = storage->original();
    // 書き足した断片は新しい置き場所へ写す。付け替えは開いた直後に 1 回だけなので、量はわずか。
    auto root = detail::transform(root_, [&](const Node& node) {
        const char* data = storage_->owns(node.data) ? after.data() + (node.data - before.data())
                                                     : storage->append(node.bytes()).data();
        return detail::Piece{data, node.size, node.newlines};
    });
    return {std::move(storage), std::move(root), counted_};
}

std::size_t Text::line_count() const noexcept {
    LORICA_PRE(counted());
    return detail::newlines_of(root_) + 1;
}

std::size_t Text::line_of(std::size_t offset) const noexcept {
    LORICA_PRE(counted() && offset <= size());
    std::size_t line = 0;
    const Node* node = root_.get();
    while (node != nullptr) {
        const std::size_t before = detail::size_of(node->left);
        if (offset < before) {
            node = node->left.get();
            continue;
        }
        line += detail::newlines_of(node->left);
        offset -= before;
        if (offset < node->size) return line + detail::count_part(*storage_, node->data, offset);
        line += node->newlines;
        offset -= node->size;
        node = node->right.get();
    }
    return line;
}

std::size_t Text::line_start(std::size_t line) const noexcept {
    LORICA_PRE(counted());
    if (line == 0) return 0;
    std::size_t wanted = line - 1;
    if (wanted >= detail::newlines_of(root_)) return size();
    std::size_t offset = 0;
    const Node* node = root_.get();
    while (true) {
        const std::size_t before = detail::newlines_of(node->left);
        if (wanted < before) {
            node = node->left.get();
            continue;
        }
        wanted -= before;
        offset += detail::size_of(node->left);
        if (wanted < node->newlines)
            return offset + detail::find_in_piece(*storage_, *node, wanted) + 1;
        wanted -= node->newlines;
        offset += node->size;
        node = node->right.get();
    }
}

std::string_view Text::chunk_at(std::size_t offset) const noexcept {
    const Node* node = root_.get();
    while (node != nullptr) {
        const std::size_t before = detail::size_of(node->left);
        if (offset < before) {
            node = node->left.get();
        } else if (offset < before + node->size) {
            return node->bytes().substr(offset - before);
        } else {
            offset -= before + node->size;
            node = node->right.get();
        }
    }
    return {};
}

std::string_view Text::chunk_before(std::size_t offset) const noexcept {
    const Node* node = root_.get();
    while (node != nullptr && offset > 0) {
        const std::size_t before = detail::size_of(node->left);
        if (offset <= before) {
            node = node->left.get();
        } else if (offset <= before + node->size) {
            return node->bytes().substr(0, offset - before);
        } else {
            offset -= before + node->size;
            node = node->right.get();
        }
    }
    return {};
}

std::string Text::slice(std::size_t begin, std::size_t end) const {
    std::string out;
    out.reserve(end - begin);
    for_each_chunk(begin, end, [&out](std::string_view chunk) {
        out.append(chunk);
        return true;
    });
    return out;
}

std::string_view Text::view(std::size_t begin, std::size_t end, std::string& scratch) const {
    const auto chunk = chunk_at(begin);
    if (chunk.size() >= end - begin) return chunk.substr(0, end - begin);
    scratch.clear();
    for_each_chunk(begin, end, [&scratch](std::string_view part) {
        scratch.append(part);
        return true;
    });
    return scratch;
}

std::size_t Text::find_newline(std::size_t from, std::size_t limit) const noexcept {
    std::size_t found = npos;
    for_each_chunk(from, std::min(limit, size()), [&](std::string_view chunk) {
        const std::size_t at = base::find_newline(chunk);
        if (at != base::kNotFound) found = from + at;
        from += chunk.size();
        return at == base::kNotFound;
    });
    return found;
}

std::size_t Text::line_begin(std::size_t at) const noexcept {
    const std::size_t from = at;
    while (at > 0) {
        if (counted_ && from - at >= detail::kLocalScan) return line_start(line_of(at));
        auto chunk = chunk_before(at);
        if (chunk.size() > detail::kLocalScan)
            chunk.remove_prefix(chunk.size() - detail::kLocalScan);
        const std::size_t found = base::find_last_newline(chunk);
        if (found != base::kNotFound) return at - chunk.size() + found + 1;
        at -= chunk.size();
    }
    return 0;
}

std::size_t Text::line_end(std::size_t at) const noexcept {
    const std::size_t near = find_newline(at, at + detail::kLocalScan);
    if (near != npos) return near;
    if (at + detail::kLocalScan >= size()) return size();
    if (!counted_) {
        const std::size_t far = find_newline(at + detail::kLocalScan, size());
        return far == npos ? size() : far;
    }
    const std::size_t line = line_of(at);
    return line + 1 < line_count() ? line_start(line + 1) - 1 : size();
}

std::size_t Text::piece_count() const noexcept { return detail::count_nodes(root_); }

} // namespace velox::text
