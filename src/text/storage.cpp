// Domain: text-buffer
#include "velox/text/storage.h"

#include <lorica/contracts.hpp>

#include <algorithm>
#include <cstring>
#include <functional>

namespace velox::text {

std::string_view Storage::original() const noexcept {
    if (const auto* file = std::get_if<MappedFile>(&original_)) return file->bytes();
    return std::get<std::string>(original_);
}

LineIndex Storage::count_lines(base::JobPool& pool, const base::CancelFlag& cancel) const {
    if (const auto* file = std::get_if<MappedFile>(&original_))
        return LineIndex::build(*file, pool, cancel, {});
    return LineIndex::build(std::get<std::string>(original_), pool, cancel);
}

std::string Storage::copy_original(base::JobPool& pool) const {
    const auto* const file = std::get_if<MappedFile>(&original_);
    if (file == nullptr) return std::get<std::string>(original_);
    constexpr std::size_t kPart = 1 << 20;
    const std::size_t size = file->bytes().size();
    std::string out;
    out.resize_and_overwrite(size, [&](char* at, std::size_t count) {
        pool.parallel_for((count + kPart - 1) / kPart, base::Priority::Low, [&](std::size_t part) {
            const std::size_t begin = part * kPart;
            const std::size_t length = std::min(kPart, count - begin);
            const auto read = file->read(begin, length, {at + begin, length});
            if (read.data() != at + begin) std::memcpy(at + begin, read.data(), read.size());
        });
        return count;
    });
    return out;
}

bool Storage::owns(const char* at) const noexcept {
    const auto bytes = original();
    return !std::less<>{}(at, bytes.data()) && std::less<>{}(at, bytes.data() + bytes.size());
}

std::string_view Storage::append(std::string_view bytes) {
    LORICA_PRE(bytes.size() <= kMaxPiece);
    if (kBlock - used_ < bytes.size()) {
        blocks_.push_back(std::make_unique_for_overwrite<char[]>(kBlock));
        used_ = 0;
    }
    if (blocks_.empty()) return {};
    char* const at = blocks_.back().get() + used_;
    if (!bytes.empty()) std::memcpy(at, bytes.data(), bytes.size());
    used_ += bytes.size();
    return {at, bytes.size()};
}

const LineIndex& Storage::index() const noexcept {
    static const LineIndex kEmpty;
    return indexed_.load(std::memory_order_acquire) ? index_ : kEmpty;
}

void Storage::set_index(LineIndex index) {
    index_ = std::move(index);
    indexed_.store(true, std::memory_order_release);
}

std::uint32_t Storage::next_priority() noexcept {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return random_;
}

} // namespace velox::text
