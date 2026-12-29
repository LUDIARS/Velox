// Domain: editing
#include "velox/editor/motion.h"

#include "velox/base/unicode.h"

#include <algorithm>
#include <string>

namespace velox::editor {
namespace {

using base::CharClass;
using text::Text;

base::Decoded read_at(const Text& text, std::size_t at) {
    std::string scratch;
    return base::decode_utf8(text.view(at, std::min(at + 4, text.size()), scratch));
}

/// at の直前の文字の先頭。at は 0 より大きいこと。
std::size_t step_back(const Text& text, std::size_t at) {
    std::string scratch;
    const std::size_t from = at > 4 ? at - 4 : 0;
    const auto bytes = text.view(from, at, scratch);
    for (std::size_t back = 1; back <= bytes.size(); ++back) {
        const auto decoded = base::decode_utf8(bytes.substr(bytes.size() - back));
        if (decoded.valid && decoded.length == back) return at - back;
    }
    return at - 1;
}

bool is_regional(char32_t value) noexcept { return value >= 0x1F1E6 && value <= 0x1F1FF; }
constexpr char32_t kJoiner = 0x200D;

} // namespace

std::size_t next_character(const Text& text, std::size_t at) {
    if (at >= text.size()) return text.size();
    auto current = read_at(text, at);
    const char32_t first = current.value;
    at += current.length;
    if (first == U'\r') return at < text.size() && read_at(text, at).value == U'\n' ? at + 1 : at;
    if (first == U'\n') return at;
    bool joined = false;
    bool regional = is_regional(first);
    while (at < text.size()) {
        current = read_at(text, at);
        const bool pair = regional && is_regional(current.value);
        if (!base::is_extending(current.value) && !joined && !pair) return at;
        joined = current.value == kJoiner;
        regional = false;
        at += current.length;
    }
    return at;
}

std::size_t previous_character(const Text& text, std::size_t at) {
    if (at == 0) return 0;
    // 前へ少し戻った所から進み直して、文字のまとまりの切れ目を合わせる。
    std::size_t begin = step_back(text, at);
    const char32_t last = read_at(text, begin).value;
    if (last == U'\n')
        return begin > 0 && read_at(text, begin - 1).value == U'\r' ? begin - 1 : begin;
    if (last < 0x300) return begin;
    std::size_t from = begin;
    for (int i = 0; i < 16 && from > 0; ++i) {
        const std::size_t before = step_back(text, from);
        const char32_t value = read_at(text, before).value;
        if (value == U'\n') break;
        from = before;
        if (value < 0x300) break;
    }
    while (from < at) {
        begin = from;
        from = next_character(text, from);
    }
    return begin;
}

std::size_t next_word(const Text& text, std::size_t at) {
    const auto kind = [&](std::size_t where) { return base::classify(read_at(text, where).value); };
    while (at < text.size() && kind(at) == CharClass::Space) at = next_character(text, at);
    if (at >= text.size()) return text.size();
    const CharClass first = kind(at);
    CharClass previous = first;
    while (at < text.size()) {
        const CharClass now = kind(at);
        // 漢字に続くひらがなは送り仮名とみなして、1 つの単語にする。
        const bool okurigana = previous == CharClass::Han && now == CharClass::Hiragana;
        if (now != previous && !okurigana) break;
        previous = now;
        at = next_character(text, at);
    }
    return at;
}

std::size_t previous_word(const Text& text, std::size_t at) {
    const auto kind = [&](std::size_t where) { return base::classify(read_at(text, where).value); };
    while (at > 0 && kind(previous_character(text, at)) == CharClass::Space)
        at = previous_character(text, at);
    if (at == 0) return 0;
    CharClass following = kind(previous_character(text, at));
    while (at > 0) {
        const std::size_t before = previous_character(text, at);
        const CharClass now = kind(before);
        const bool okurigana = now == CharClass::Han && following == CharClass::Hiragana;
        if (now != following && !okurigana) break;
        following = now;
        at = before;
    }
    return at;
}

Selection word_at(const Text& text, std::size_t at) {
    const std::size_t line_begin = text.line_begin(at);
    const std::size_t line_end = line_content_end(text, at);
    if (line_begin == line_end) return Selection::caret(at);
    if (at >= line_end) at = previous_character(text, line_end);
    const auto kind = [&](std::size_t where) { return base::classify(read_at(text, where).value); };
    const CharClass wanted = kind(at);
    std::size_t begin = at;
    while (begin > line_begin && kind(previous_character(text, begin)) == wanted)
        begin = previous_character(text, begin);
    std::size_t end = at;
    while (end < line_end && kind(end) == wanted) end = next_character(text, end);
    return {begin, end};
}

std::size_t line_content_end(const Text& text, std::size_t at) {
    const std::size_t end = text.line_end(at);
    if (end < text.size() && end > 0 && end > text.line_begin(at) &&
        text.chunk_before(end).back() == '\r')
        return end - 1;
    return end;
}

std::size_t first_non_blank(const Text& text, std::size_t line_begin) {
    std::size_t at = line_begin;
    text.for_each_chunk(line_begin, text.size(), [&at](std::string_view chunk) {
        const std::size_t found = chunk.find_first_not_of(" \t");
        at += found == std::string_view::npos ? chunk.size() : found;
        return found == std::string_view::npos;
    });
    return at;
}

std::size_t snap_to_character(const Text& text, std::size_t at) {
    if (at >= text.size()) return text.size();
    std::string scratch;
    const std::size_t from = at > 3 ? at - 3 : 0;
    return from +
           base::floor_boundary(text.view(from, std::min(at + 4, text.size()), scratch), at - from);
}

} // namespace velox::editor
