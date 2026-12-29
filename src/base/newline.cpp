// Domain: foundation
#include "velox/base/newline.h"

#include <immintrin.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>

namespace velox::base {
namespace {

constexpr std::size_t kLane = 32;

std::uint32_t newline_mask(const char* at) noexcept {
    __m256i block{};
    std::memcpy(&block, at, kLane);
    const __m256i hit = _mm256_cmpeq_epi8(block, _mm256_set1_epi8('\n'));
    return static_cast<std::uint32_t>(_mm256_movemask_epi8(hit));
}

} // namespace

std::size_t count_newlines(std::string_view bytes) noexcept {
    const char* at = bytes.data();
    std::size_t left = bytes.size();
    std::size_t total = 0;
    const __m256i newline = _mm256_set1_epi8('\n');
    // 255 回までは 8 bit の桁あふれが起きないので、まとめて足してから合計する。
    while (left >= kLane) {
        const std::size_t rounds = std::min<std::size_t>(left / kLane, 255);
        __m256i sums = _mm256_setzero_si256();
        for (std::size_t i = 0; i < rounds; ++i) {
            __m256i block{};
            std::memcpy(&block, at, kLane);
            sums = _mm256_sub_epi8(sums, _mm256_cmpeq_epi8(block, newline));
            at += kLane;
        }
        const __m256i wide = _mm256_sad_epu8(sums, _mm256_setzero_si256());
        total +=
            static_cast<std::size_t>(_mm256_extract_epi64(wide, 0) + _mm256_extract_epi64(wide, 1) +
                                     _mm256_extract_epi64(wide, 2) + _mm256_extract_epi64(wide, 3));
        left -= rounds * kLane;
    }
    return total + static_cast<std::size_t>(std::count(at, at + left, '\n'));
}

std::size_t find_newline(std::string_view bytes) noexcept {
    std::size_t at = 0;
    for (; at + kLane <= bytes.size(); at += kLane) {
        if (const auto mask = newline_mask(bytes.data() + at)) {
            return at + static_cast<std::size_t>(std::countr_zero(mask));
        }
    }
    for (; at < bytes.size(); ++at) {
        if (bytes[at] == '\n') return at;
    }
    return kNotFound;
}

std::size_t find_last_newline(std::string_view bytes) noexcept {
    std::size_t end = bytes.size();
    for (; end >= kLane; end -= kLane) {
        if (const auto mask = newline_mask(bytes.data() + end - kLane)) {
            return end - 1 - static_cast<std::size_t>(std::countl_zero(mask));
        }
    }
    while (end > 0) {
        if (bytes[--end] == '\n') return end;
    }
    return kNotFound;
}

std::size_t find_nth_newline(std::string_view bytes, std::size_t n) noexcept {
    std::size_t at = 0;
    for (; at + kLane <= bytes.size(); at += kLane) {
        auto mask = newline_mask(bytes.data() + at);
        const auto hits = static_cast<std::size_t>(std::popcount(mask));
        if (n >= hits) {
            n -= hits;
            continue;
        }
        for (; n > 0; --n) mask &= mask - 1;
        return at + static_cast<std::size_t>(std::countr_zero(mask));
    }
    for (; at < bytes.size(); ++at) {
        if (bytes[at] == '\n' && n-- == 0) return at;
    }
    return kNotFound;
}

} // namespace velox::base
