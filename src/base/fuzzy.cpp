// Domain: foundation
#include "velox/base/fuzzy.h"

#include <algorithm>

namespace velox::base {
namespace {

char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool same(char a, char b) noexcept { return lower(a) == lower(b); }
bool boundary(std::string_view text, std::size_t at) noexcept {
    if (at == 0) return true;
    const char before = text[at - 1];
    return before == ' ' || before == '/' || before == '\\' || before == '.' || before == '_' ||
           before == '-' || (text[at] >= 'A' && text[at] <= 'Z' && before >= 'a' && before <= 'z');
}

} // namespace

std::optional<int> match_score(std::string_view query, std::string_view candidate) {
    if (query.empty()) return 0;
    // そのままの並びで含むものを、とびとびに合うものより上に置く。
    const auto whole = std::ranges::search(candidate, query, same);
    if (!whole.empty()) {
        const auto at = static_cast<std::size_t>(whole.begin() - candidate.begin());
        return 10'000 + (boundary(candidate, at) ? 1000 : 0) -
               static_cast<int>(std::min<std::size_t>(at, 500)) -
               static_cast<int>(std::min<std::size_t>(candidate.size(), 400));
    }
    int score = 0;
    std::size_t at = 0;
    bool joined = false;
    for (const char wanted : query) {
        if (wanted == ' ') {
            joined = false;
            continue;
        }
        const std::size_t from = at;
        while (at < candidate.size() && !same(candidate[at], wanted)) ++at;
        if (at == candidate.size()) return std::nullopt;
        if (joined && at == from) score += 8;
        if (boundary(candidate, at)) score += 6;
        joined = true;
        ++at;
    }
    return score * 10 - static_cast<int>(std::min<std::size_t>(candidate.size(), 400)) / 4;
}

} // namespace velox::base
