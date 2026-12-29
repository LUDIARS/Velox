// Domain: text-buffer
// 本文の 1 つの版
// (スナップショット)。断片の平衡木で、編集すると新しい版ができ、古い版はそのまま残る。
#pragma once
#include "velox/text/storage.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace velox::text {

namespace detail {
struct Node;
using NodePtr = std::shared_ptr<const Node>;
} // namespace detail

/// Thread-safety: 値として読むだけなら thread-safe。insert と replace は UI スレッドだけ (Storage
/// に書き足す)
class Text {
public:
    static constexpr std::size_t npos = std::string_view::npos;

    Text();
    /// storage の元の中身全体を、コピーせずに 1 断片として持つ。
    explicit Text(std::shared_ptr<Storage> storage);
    [[nodiscard]] static Text from_string(std::string_view bytes);

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }
    [[nodiscard]] const std::shared_ptr<Storage>& storage() const noexcept { return storage_; }

    /// [begin, end) を replacement
    /// に置き換えた新しい版。改行の数が分かっている版からは、分かっている版ができる。
    [[nodiscard]] Text replace(std::size_t begin, std::size_t end,
                               std::string_view replacement) const;
    [[nodiscard]] Text insert(std::size_t at, std::string_view bytes) const {
        return replace(at, at, bytes);
    }
    [[nodiscard]] Text erase(std::size_t begin, std::size_t end) const {
        return replace(begin, end, {});
    }

    /// 行の数え上げが済んでいるか。済むまで line_count などは呼べない。
    [[nodiscard]] bool counted() const noexcept { return counted_; }
    /// storage のインデックスを使って改行の数を入れた版。インデックスがまだ無ければ同じ版を返す。
    [[nodiscard]] Text with_counts() const;
    /// 元の中身を別の置き場所 (同じバイト列) へ付け替えた版。
    [[nodiscard]] Text rebased(std::shared_ptr<Storage> storage) const;

    [[nodiscard]] std::size_t line_count() const noexcept;                // 改行の数 + 1
    [[nodiscard]] std::size_t line_of(std::size_t offset) const noexcept; // 0 始まり
    [[nodiscard]] std::size_t line_start(
        std::size_t line) const noexcept; // line >= line_count なら size

    /// offset を含む連続した断片の残り。offset == size なら空。
    [[nodiscard]] std::string_view chunk_at(std::size_t offset) const noexcept;
    /// offset の直前で終わる連続した断片。offset == 0 なら空。
    [[nodiscard]] std::string_view chunk_before(std::size_t offset) const noexcept;
    /// [begin, end) の断片を順に渡す。fn が false を返したら止める。
    template <std::predicate<std::string_view> Fn>
    void for_each_chunk(std::size_t begin, std::size_t end, Fn&& fn) const {
        while (begin < end) {
            const auto chunk = chunk_at(begin).substr(0, end - begin);
            if (chunk.empty() || !fn(chunk)) return;
            begin += chunk.size();
        }
    }
    [[nodiscard]] std::string slice(std::size_t begin, std::size_t end) const;
    [[nodiscard]] std::string str() const { return slice(0, size()); }
    /// [begin, end) が 1 断片に収まればそのビュー、またがれば scratch に写したビュー。
    [[nodiscard]] std::string_view view(std::size_t begin, std::size_t end,
                                        std::string& scratch) const;

    /// from 以降、limit より前にある最初の改行の位置。無ければ npos。
    [[nodiscard]] std::size_t find_newline(std::size_t from, std::size_t limit) const noexcept;
    /// at を含む行の先頭。
    [[nodiscard]] std::size_t line_begin(std::size_t at) const noexcept;
    /// at を含む行の改行の位置 (無ければ size)。
    [[nodiscard]] std::size_t line_end(std::size_t at) const noexcept;

    /// 断片の数。テストと診断のため。
    [[nodiscard]] std::size_t piece_count() const noexcept;
    /// 同じ版か (中身の比較ではない)。
    [[nodiscard]] bool same_version(const Text& other) const noexcept {
        return root_ == other.root_;
    }

private:
    Text(std::shared_ptr<Storage> storage, detail::NodePtr root, bool counted);

    std::shared_ptr<Storage> storage_;
    detail::NodePtr root_; // 空の本文では null
    bool counted_ = false;
};

} // namespace velox::text
