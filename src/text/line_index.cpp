// Domain: text-buffer
#include "velox/text/line_index.h"

#include "velox/base/newline.h"

#include <lorica/contracts.hpp>

#include <algorithm>
#include <concepts>

namespace velox::text {

namespace {

// 1 回の受け渡しで 256 KiB 分を数える。写して読むときのバッファが L2
// キャッシュに収まる大きさにする。
constexpr std::size_t kBatch = 4;
constexpr std::size_t kBatchBytes = kBatch * LineIndex::kChunk;

/// read(offset, length) が返す中身を数え、累計にする。打ち切られたら空。
template <std::invocable<std::size_t, std::size_t> Read>
std::vector<std::size_t> count_all(std::size_t size, base::JobPool& pool,
                                   const base::CancelFlag& cancel, const Read& read) {
    const std::size_t chunks = (size + LineIndex::kChunk - 1) / LineIndex::kChunk;
    std::vector<std::size_t> totals(chunks + 1);
    pool.parallel_for(
        (size + kBatchBytes - 1) / kBatchBytes, base::Priority::High, [&](std::size_t batch) {
            if (cancel.cancelled()) return;
            const std::size_t begin = batch * kBatchBytes;
            const std::string_view bytes = read(begin, std::min(kBatchBytes, size - begin));
            for (std::size_t at = 0; at < bytes.size(); at += LineIndex::kChunk) {
                totals[(begin + at) / LineIndex::kChunk + 1] =
                    base::count_newlines(bytes.substr(at, LineIndex::kChunk));
            }
        });
    if (cancel.cancelled()) return {};
    for (std::size_t i = 1; i < totals.size(); ++i) totals[i] += totals[i - 1];
    return totals;
}

} // namespace

LineIndex LineIndex::build(std::string_view bytes, base::JobPool& pool,
                           const base::CancelFlag& cancel) {
    LineIndex index;
    index.totals_ =
        count_all(bytes.size(), pool, cancel,
                  [bytes](std::size_t at, std::size_t length) { return bytes.substr(at, length); });
    return index;
}

LineIndex LineIndex::build(const MappedFile& file, base::JobPool& pool,
                           const base::CancelFlag& cancel) {
    LineIndex index;
    index.totals_ =
        count_all(file.bytes().size(), pool, cancel, [&file](std::size_t at, std::size_t length) {
            thread_local std::vector<char> buffer(kBatchBytes);
            return file.read(at, length, buffer);
        });
    return index;
}

std::size_t LineIndex::before(std::string_view bytes, std::size_t offset) const noexcept {
    const std::size_t chunk = offset / kChunk;
    const std::size_t inside = offset % kChunk;
    // 近い方の端から数える。
    if (inside > kChunk / 2 && chunk + 1 < totals_.size()) {
        const std::size_t end = std::min(bytes.size(), (chunk + 1) * kChunk);
        return totals_[chunk + 1] - base::count_newlines(bytes.substr(offset, end - offset));
    }
    return totals_[chunk] + base::count_newlines(bytes.substr(chunk * kChunk, inside));
}

std::size_t LineIndex::count(std::string_view bytes, std::size_t begin,
                             std::size_t end) const noexcept {
    LORICA_PRE(!empty() && begin <= end && end <= bytes.size());
    if (end - begin <= kChunk) return base::count_newlines(bytes.substr(begin, end - begin));
    return before(bytes, end) - before(bytes, begin);
}

std::size_t LineIndex::find_nth(std::string_view bytes, std::size_t begin,
                                std::size_t n) const noexcept {
    LORICA_PRE(!empty() && begin <= bytes.size());
    const std::size_t wanted = before(bytes, begin) + n;
    if (wanted >= newlines()) return std::string_view::npos;
    const auto after = std::ranges::upper_bound(totals_, wanted);
    const auto chunk = static_cast<std::size_t>(after - totals_.begin()) - 1;
    const std::size_t found =
        base::find_nth_newline(bytes.substr(chunk * kChunk, kChunk), wanted - totals_[chunk]);
    return chunk * kChunk + found;
}

std::size_t estimate_lines(std::string_view bytes) noexcept {
    const auto sample = bytes.substr(0, LineIndex::kChunk);
    if (sample.empty()) return 1;
    const double per_byte =
        static_cast<double>(base::count_newlines(sample)) / static_cast<double>(sample.size());
    return 1 + static_cast<std::size_t>(per_byte * static_cast<double>(bytes.size()));
}

} // namespace velox::text
