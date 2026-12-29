// Domain: foundation
#include "velox/base/unicode.h"

#include <immintrin.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <span>

namespace velox::base {
namespace {

struct CodepointRange {
    char32_t first;
    char32_t last;
};
#include "width_table.inc"

bool contains(std::span<const CodepointRange> table, char32_t value) noexcept {
    const auto after = std::ranges::upper_bound(table, value, {}, &CodepointRange::first);
    return after != table.begin() && value <= std::prev(after)->last;
}

constexpr bool is_trail(char byte) noexcept {
    return (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
}

} // namespace

Decoded decode_utf8(std::string_view bytes) noexcept {
    const auto lead = static_cast<unsigned char>(bytes[0]);
    if (lead < 0x80) return {lead, 1, true};
    const std::uint32_t length = lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    if (lead < 0xC2 || lead > 0xF4 || bytes.size() < length) return {};
    char32_t value = lead & (0x7FU >> length);
    for (std::uint32_t i = 1; i < length; ++i) {
        if (!is_trail(bytes[i])) return {};
        value = value << 6 | (static_cast<unsigned char>(bytes[i]) & 0x3FU);
    }
    const bool overlong = (length == 3 && value < 0x800) || (length == 4 && value < 0x10000);
    if (overlong || (value >= 0xD800 && value <= 0xDFFF) || value > 0x10FFFF) return {};
    return {value, length, true};
}

std::size_t floor_boundary(std::string_view bytes, std::size_t at) noexcept {
    if (at >= bytes.size() || !is_trail(bytes[at])) return std::min(at, bytes.size());
    for (std::size_t back = 1; back <= 3 && back <= at; ++back) {
        if (is_trail(bytes[at - back])) continue;
        const auto decoded = decode_utf8(bytes.substr(at - back));
        return decoded.valid && decoded.length > back ? at - back : at;
    }
    return at;
}

void append_utf8(std::string& out, char32_t value) {
    if (value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) value = kReplacement;
    const auto put = [&out](char32_t byte) { out.push_back(static_cast<char>(byte & 0xFF)); };
    if (value < 0x80) {
        put(value);
    } else if (value < 0x800) {
        put(0xC0 | value >> 6);
        put(0x80 | (value & 0x3F));
    } else if (value < 0x10000) {
        put(0xE0 | value >> 12);
        put(0x80 | (value >> 6 & 0x3F));
        put(0x80 | (value & 0x3F));
    } else {
        put(0xF0 | value >> 18);
        put(0x80 | (value >> 12 & 0x3F));
        put(0x80 | (value >> 6 & 0x3F));
        put(0x80 | (value & 0x3F));
    }
}

std::u32string to_utf32(std::string_view bytes) {
    std::u32string out;
    out.reserve(bytes.size());
    while (!bytes.empty()) {
        const auto decoded = decode_utf8(bytes);
        out.push_back(decoded.value);
        bytes.remove_prefix(decoded.length);
    }
    return out;
}

std::size_t find_invalid_utf8(std::string_view bytes) noexcept {
    constexpr std::size_t kLane = 32;
    std::size_t at = 0;
    while (at < bytes.size()) {
        if (at + kLane <= bytes.size()) {
            __m256i block{};
            std::memcpy(&block, bytes.data() + at, kLane);
            if (_mm256_movemask_epi8(block) == 0) { // 全部 ASCII
                at += kLane;
                continue;
            }
        }
        const std::size_t stop = std::min(bytes.size(), at + kLane);
        while (at < stop) {
            const auto decoded = decode_utf8(bytes.substr(at, 4));
            if (!decoded.valid) return at;
            at += decoded.length;
        }
    }
    return std::string_view::npos;
}

bool is_extending(char32_t value) noexcept { return value >= 0x300 && contains(kExtending, value); }

int cell_width(char32_t value) noexcept {
    if (value < 0x300) return 1;
    if (contains(kExtending, value)) return 0;
    return value >= 0x1100 && contains(kWide, value) ? 2 : 1;
}

CharClass classify(char32_t value) noexcept {
    if (value == U' ' || value == U'\t' || value == U'\n' || value == U'\r' || value == U'\u3000' ||
        value == U'\u00A0') {
        return CharClass::Space;
    }
    if (value < 0x80) {
        const bool word = (value >= U'0' && value <= U'9') || (value >= U'A' && value <= U'Z') ||
                          (value >= U'a' && value <= U'z') || value == U'_';
        return word ? CharClass::Word : CharClass::Punctuation;
    }
    if (value >= 0x3041 && value <= 0x309F) return CharClass::Hiragana;
    if ((value >= 0x30A0 && value <= 0x30FF) || (value >= 0xFF66 && value <= 0xFF9F))
        return CharClass::Katakana;
    if ((value >= 0x3400 && value <= 0x9FFF) || (value >= 0xF900 && value <= 0xFAFF) ||
        value == U'々' || (value >= 0x20000 && value <= 0x3FFFF)) {
        return CharClass::Han;
    }
    const bool punctuation =
        (value >= 0x2000 && value <= 0x2BFF) || (value >= 0x3001 && value <= 0x3020) ||
        (value >= 0xFF01 && value <= 0xFF0F) || (value >= 0xFF1A && value <= 0xFF20) ||
        (value >= 0xFF3B && value <= 0xFF40) || (value >= 0xFF5B && value <= 0xFF65);
    return punctuation ? CharClass::Punctuation : CharClass::Word;
}

} // namespace velox::base
