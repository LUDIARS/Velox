// Domain: project
#include "velox/project/ignore.h"

#include <algorithm>
#include <ranges>

namespace velox::project {
namespace {

/// pattern の先頭の [ ] に c が当てはまるか。読んだ長さを length に返す。閉じていなければ length は
/// 0。
bool class_match(std::string_view pattern, char c, std::size_t& length) noexcept {
    std::size_t at = 1;
    const bool negated = at < pattern.size() && (pattern[at] == '!' || pattern[at] == '^');
    if (negated) ++at;
    bool found = false;
    for (bool first = true; at < pattern.size() && (first || pattern[at] != ']'); first = false) {
        char low = pattern[at++];
        if (low == '\\' && at < pattern.size()) low = pattern[at++];
        char high = low;
        if (at + 1 < pattern.size() && pattern[at] == '-' && pattern[at + 1] != ']') {
            high = pattern[at + 1];
            at += 2;
        }
        found = found || (static_cast<unsigned char>(c) >= static_cast<unsigned char>(low) &&
                          static_cast<unsigned char>(c) <= static_cast<unsigned char>(high));
    }
    length = at < pattern.size() ? at + 1 : 0;
    return found != negated;
}

} // namespace

bool glob_match(std::string_view pattern, std::string_view path) noexcept {
    std::size_t p = 0;
    std::size_t s = 0;
    // * と ** のそれぞれについて、最後に戻れる場所だけを覚える。
    std::size_t star_p = std::string_view::npos;
    std::size_t star_s = 0;
    std::size_t deep_p = std::string_view::npos;
    std::size_t deep_s = 0;
    while (s < path.size()) {
        if (p < pattern.size()) {
            const char c = pattern[p];
            if (c == '*' && p + 1 < pattern.size() && pattern[p + 1] == '*') {
                p += 2;
                // "**/" は 0 個以上のフォルダー。
                const bool folders = p < pattern.size() && pattern[p] == '/';
                if (folders) ++p;
                if (p == pattern.size() && !folders) return true;
                deep_p = p;
                deep_s = s;
                star_p = std::string_view::npos;
                continue;
            }
            if (c == '*') {
                star_p = ++p;
                star_s = s;
                continue;
            }
            if (c == '?' && path[s] != '/') {
                ++p;
                ++s;
                continue;
            }
            if (c == '[' && path[s] != '/') {
                std::size_t length = 0;
                if (class_match(pattern.substr(p), path[s], length) && length > 0) {
                    p += length;
                    ++s;
                    continue;
                }
            } else {
                const bool escaped = c == '\\' && p + 1 < pattern.size();
                if ((escaped ? pattern[p + 1] : c) == path[s] && c != '?') {
                    p += escaped ? 2 : 1;
                    ++s;
                    continue;
                }
            }
        }
        if (star_p != std::string_view::npos && path[star_s] != '/') {
            p = star_p;
            s = ++star_s;
            continue;
        }
        if (deep_p == std::string_view::npos) return false;
        // ** はフォルダーの切れ目ごとに試す。
        while (deep_s < path.size() && path[deep_s] != '/') ++deep_s;
        if (deep_s == path.size()) return false;
        s = ++deep_s;
        p = deep_p;
        star_p = std::string_view::npos;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

IgnoreRules IgnoreRules::parse(std::string_view text) {
    IgnoreRules out;
    for (const auto part : text | std::views::split('\n')) {
        std::string_view line(part.begin(), part.end());
        if (line.ends_with('\r')) line.remove_suffix(1);
        // 末尾の空白は、\ で守られていなければ数えない。
        while (line.ends_with(' ') && !line.ends_with("\\ ")) line.remove_suffix(1);
        if (line.empty() || line.front() == '#') continue;
        Rule rule;
        if (line.front() == '!') {
            rule.negated = true;
            line.remove_prefix(1);
        }
        if (line.ends_with('/')) {
            rule.directory_only = true;
            line.remove_suffix(1);
        }
        if (line.starts_with('/')) {
            rule.anchored = true;
            line.remove_prefix(1);
        }
        rule.anchored = rule.anchored || line.contains('/');
        if (line.empty()) continue;
        rule.pattern = line;
        out.rules_.push_back(std::move(rule));
    }
    return out;
}

std::optional<bool> IgnoreRules::ignored(std::string_view path, bool directory) const noexcept {
    const std::size_t slash = path.rfind('/');
    const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    for (const auto& rule : rules_ | std::views::reverse)
        if ((directory || !rule.directory_only) &&
            glob_match(rule.pattern, rule.anchored ? path : name))
            return !rule.negated;
    return std::nullopt;
}

bool is_ignored(const IgnoreStack* stack, std::string_view path, bool directory) noexcept {
    for (; stack != nullptr; stack = stack->parent.get())
        if (const auto decided = stack->rules.ignored(path.substr(stack->base.size()), directory))
            return *decided;
    return false;
}

} // namespace velox::project
