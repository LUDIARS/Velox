// Domain: search
#include "literal.h"

#include <immintrin.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace velox::search {
namespace {

constexpr char lower(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}
constexpr char upper(char c) noexcept {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - ('a' - 'A')) : c;
}

/// ソースコードと文章でよく出るバイトほど大きい。小さいものを目印に選ぶ。
constexpr int commonness(char c) noexcept {
    constexpr std::string_view kOrder =
        " etaoinsrlcdupmhgf_byv.,()-;:=/\"wk0*1<>'x&2{}T+S[]CAIqEzRNPj";
    const std::size_t at = kOrder.find(c);
    if (at != std::string_view::npos) return static_cast<int>(kOrder.size() - at) + 10;
    // UTF-8 の漢字とかなは、先頭のバイトがどれも同じになりやすい。
    return static_cast<unsigned char>(c) >= 0xE3 && static_cast<unsigned char>(c) <= 0xE9 ? 40 : 0;
}

} // namespace

Literal::Literal(std::string needle, bool match_case)
    : needle_(std::move(needle)), match_case_(match_case) {
    if (!match_case_) std::ranges::transform(needle_, needle_.begin(), lower);
    for (std::size_t i = 1; i < needle_.size(); ++i)
        if (commonness(needle_[i]) < commonness(needle_[first_])) first_ = i;
    second_ = first_ == 0 ? needle_.size() - 1 : 0;
    for (std::size_t i = 0; i < needle_.size(); ++i)
        if (i != first_ && commonness(needle_[i]) < commonness(needle_[second_])) second_ = i;
}

bool Literal::matches(const char* at) const noexcept {
    if (match_case_) return std::memcmp(at, needle_.data(), needle_.size()) == 0;
    for (std::size_t i = 0; i < needle_.size(); ++i)
        if (lower(at[i]) != needle_[i]) return false;
    return true;
}

std::size_t Literal::find(std::string_view bytes, std::size_t from) const noexcept {
    const std::size_t length = needle_.size();
    if (bytes.size() < length || from > bytes.size() - length) return std::string_view::npos;
    const char* const data = bytes.data();
    const std::size_t last = bytes.size() - length; // 始まりになれる最後の位置
    std::size_t at = from;
    const __m256i first_low = _mm256_set1_epi8(needle_[first_]);
    const __m256i second_low = _mm256_set1_epi8(needle_[second_]);
    const __m256i first_up =
        _mm256_set1_epi8(match_case_ ? needle_[first_] : upper(needle_[first_]));
    const __m256i second_up =
        _mm256_set1_epi8(match_case_ ? needle_[second_] : upper(needle_[second_]));
    const auto load = [](const char* p) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): AVX2 の読み込み (§C2.5)
        return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p));
    };
    for (; at + 32 <= last + 1; at += 32) {
        const __m256i a = load(data + at + first_);
        const __m256i b = load(data + at + second_);
        const __m256i hit = _mm256_and_si256(
            _mm256_or_si256(_mm256_cmpeq_epi8(a, first_low), _mm256_cmpeq_epi8(a, first_up)),
            _mm256_or_si256(_mm256_cmpeq_epi8(b, second_low), _mm256_cmpeq_epi8(b, second_up)));
        for (auto mask = static_cast<std::uint32_t>(_mm256_movemask_epi8(hit)); mask != 0;
             mask &= mask - 1) {
            const std::size_t candidate = at + static_cast<std::size_t>(std::countr_zero(mask));
            if (matches(data + candidate)) return candidate;
        }
    }
    for (; at <= last; ++at)
        if (matches(data + at)) return at;
    return std::string_view::npos;
}

} // namespace velox::search
