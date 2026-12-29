// Domain: search
#include "velox/search/finder.h"

#include <algorithm>
#include <atomic>

namespace velox::search {
namespace {

using text::Text;

constexpr std::size_t kPart = 1 << 20;

/// at 以降の最初の行の始まり。とても長い行では、行の途中でも切る (limit
/// まで探しても改行が無いとき)。
std::size_t line_boundary(const Text& text, std::size_t at) {
    if (at == 0 || at >= text.size()) return std::min(at, text.size());
    constexpr std::size_t kFar = 1 << 20;
    const std::size_t newline = text.find_newline(at - 1, std::min(at + kFar, text.size()));
    if (newline != Text::npos) return newline + 1;
    if (at + kFar >= text.size()) return text.size();
    // UTF-8 の文字の途中では切らない。
    while (at < text.size() &&
           (static_cast<unsigned char>(text.chunk_at(at).front()) & 0xC0) == 0x80)
        ++at;
    return at;
}

} // namespace

Found find_all(const Text& text, const Pattern& pattern, base::JobPool& pool,
               const base::CancelFlag& cancel, std::size_t limit) {
    const std::size_t parts = text.size() / kPart + 1;
    const std::size_t extra = pattern.spans_lines();
    std::vector<std::vector<Match>> found(parts);
    std::atomic<std::size_t> total = 0;
    pool.parallel_for(parts, base::Priority::Normal, [&](std::size_t part) {
        if (cancel.cancelled() || total.load(std::memory_order_relaxed) > limit) return;
        const std::size_t begin = line_boundary(text, part * kPart);
        const std::size_t end =
            part + 1 == parts ? text.size() : line_boundary(text, (part + 1) * kPart);
        if (begin >= end) return;
        // 改行を含む文字列は、次の部分にはみ出す一致も拾う。
        std::string scratch;
        const std::string_view bytes =
            text.view(begin, std::min(end + extra, text.size()), scratch);
        auto& out = found[part];
        for (std::size_t at = 0;;) {
            const auto match = pattern.find(bytes, at);
            if (!match || begin + match->begin >= end) break;
            out.push_back({begin + match->begin, begin + match->end});
            at = match->end;
            if (out.size() % 4096 == 0 && (cancel.cancelled() || out.size() > limit)) break;
        }
        total.fetch_add(out.size(), std::memory_order_relaxed);
    });
    Found result;
    if (cancel.cancelled()) {
        result.cancelled = true;
        return result;
    }
    result.matches.reserve(std::min(total.load(), limit));
    for (const auto& part : found)
        for (const auto& match : part) {
            // 部分の境目では、前の部分の一致と重なることがある (改行を含む文字列だけ)。
            if (!result.matches.empty() && match.begin < result.matches.back().end) continue;
            if (result.matches.size() == limit) {
                result.truncated = true;
                return result;
            }
            result.matches.push_back(match);
        }
    return result;
}

std::vector<Match> find_lines(const Text& text, const Pattern& pattern, std::size_t begin,
                              std::size_t end) {
    // 巨大な行では、見えている範囲の少し外までにする。
    constexpr std::size_t kMargin = 4096;
    const std::size_t extra = pattern.spans_lines();
    const std::size_t low = begin > kMargin + extra ? begin - kMargin - extra : 0;
    std::size_t first = begin;
    while (first > low) {
        const auto chunk = text.chunk_before(first);
        const auto part = chunk.substr(chunk.size() - std::min(chunk.size(), first - low));
        const std::size_t newline = part.rfind('\n');
        if (newline != std::string_view::npos) {
            first = first - part.size() + newline + 1;
            break;
        }
        first -= part.size();
    }
    while (first > 0 && first < text.size() &&
           (static_cast<unsigned char>(text.chunk_at(first).front()) & 0xC0) == 0x80)
        ++first;
    if (extra > 0) first = low;
    const std::size_t high = std::min(end + kMargin + extra, text.size());
    const std::size_t newline = text.find_newline(end, high);
    const std::size_t last = newline == Text::npos || extra > 0 ? high : newline;
    std::string scratch;
    const std::string_view bytes = text.view(first, last, scratch);
    std::vector<Match> out;
    for (std::size_t at = 0; out.size() < 10'000;) {
        const auto match = pattern.find(bytes, at);
        if (!match || first + match->begin >= end) break;
        at = match->end;
        if (first + match->end > begin) out.push_back({first + match->begin, first + match->end});
    }
    return out;
}

std::size_t nearest(const std::vector<Match>& matches, std::size_t at, bool forward) noexcept {
    if (matches.empty()) return 0;
    const auto found =
        std::ranges::lower_bound(matches, at, {}, forward ? &Match::begin : &Match::end);
    if (forward)
        return found == matches.end() ? 0 : static_cast<std::size_t>(found - matches.begin());
    return found == matches.begin() ? matches.size() - 1
                                    : static_cast<std::size_t>(found - matches.begin()) - 1;
}

Rewrite replace_all(const Text& text, const Pattern& pattern, const std::vector<Match>& matches,
                    std::string_view replacement) {
    Rewrite out;
    if (matches.empty()) return out;
    out.change.begin = matches.front().begin;
    out.change.old_end = matches.back().end;
    out.count = matches.size();
    out.replacement.reserve(out.change.old_end - out.change.begin);
    std::size_t copied = out.change.begin;
    std::string scratch;
    for (const auto& match : matches) {
        text.for_each_chunk(copied, match.begin, [&](std::string_view chunk) {
            out.replacement += chunk;
            return true;
        });
        // $1 などのために、一致した行の全体を渡す。
        const std::size_t line = text.line_begin(match.begin);
        const std::size_t line_end = std::max(text.line_end(match.end), match.end);
        const std::string_view bytes = text.view(line, line_end, scratch);
        out.replacement +=
            pattern.expand(bytes, {match.begin - line, match.end - line}, replacement);
        copied = match.end;
    }
    return out;
}

} // namespace velox::search
