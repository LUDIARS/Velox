// Domain: text-buffer
// 疎な行インデックス。元の中身を 64 KiB ごとに区切り、改行の累計だけを持つ。
#pragma once
#include "velox/base/jobs.h"
#include "velox/text/mapped_file.h"

#include <cstddef>
#include <string_view>
#include <vector>

namespace velox::text {

/// Thread-safety: 作り終えたあとは読み取りだけなので thread-safe
class LineIndex {
public:
    static constexpr std::size_t kChunk = 65536;

    /// ファイルの数え方。
    struct Plan {
        /// 1 回の受け渡しで数える大きさ。kChunk の倍数。写して読むときのバッファが L2
        /// キャッシュに収まる大きさにする。
        std::size_t batch = 4 * kChunk;
        bool copy = true; // マップをたどらず、読み込んで数える
    };

    /// 全体を数える。打ち切られたら空のインデックスを返す。
    [[nodiscard]] static LineIndex build(std::string_view bytes, base::JobPool& pool,
                                         const base::CancelFlag& cancel);
    [[nodiscard]] static LineIndex build(const MappedFile& file, base::JobPool& pool,
                                         const base::CancelFlag& cancel, const Plan& plan);

    [[nodiscard]] bool empty() const noexcept { return totals_.empty(); }
    [[nodiscard]] std::size_t newlines() const noexcept {
        return totals_.empty() ? 0 : totals_.back();
    }
    /// [begin, end) の改行の数。bytes は build に渡したものと同じ中身であること (find_nth も同じ)。
    [[nodiscard]] std::size_t count(std::string_view bytes, std::size_t begin,
                                    std::size_t end) const noexcept;
    /// begin 以降で n 番目 (0 始まり) の改行の位置。無ければ npos。
    [[nodiscard]] std::size_t find_nth(std::string_view bytes, std::size_t begin,
                                       std::size_t n) const noexcept;

private:
    [[nodiscard]] std::size_t before(std::string_view bytes, std::size_t offset) const noexcept;

    std::vector<std::size_t> totals_; // totals_[i] は i 番目のチャンクより前の改行の数
};

/// 先頭 64 KiB の平均行長から推定した全体の行数。
[[nodiscard]] std::size_t estimate_lines(std::string_view bytes) noexcept;

} // namespace velox::text
