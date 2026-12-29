// Domain: editing
#include "velox/editor/diff.h"

#include <algorithm>
#include <cstdint>

namespace velox::editor {
namespace {

using Lines = std::span<const std::string_view>;
constexpr std::int64_t kMostEdits = 2000; // これより違いが多ければ、細かく調べない

/// Myers の方法で、a から b への最短の書き換えをたどる。keep(i, j) は同じ行の組を後ろから呼ぶ。
template <class Keep>
bool shortest(Lines a, Lines b, Keep keep) {
    const auto n = static_cast<std::int64_t>(a.size());
    const auto m = static_cast<std::int64_t>(b.size());
    const std::int64_t most = std::min(n + m, kMostEdits);
    const auto at = [](std::int64_t i) { return static_cast<std::size_t>(i); };
    // furthest[k + most + 1] は、斜めの線 k の上で進めた a の位置。手数ごとに写しを取っておく。
    std::vector<std::int64_t> furthest(at(2 * most + 3), 0);
    std::vector<std::vector<std::int64_t>> steps;
    const std::int64_t zero = most + 1;
    for (std::int64_t d = 0; d <= most; ++d) {
        // 次の段が使うのは、−d から d までの線だけ。
        steps.emplace_back(furthest.begin() + (zero - d - 1), furthest.begin() + (zero + d + 2));
        for (std::int64_t k = -d; k <= d; k += 2) {
            const bool down =
                k == -d || (k != d && furthest[at(zero + k - 1)] < furthest[at(zero + k + 1)]);
            std::int64_t x = down ? furthest[at(zero + k + 1)] : furthest[at(zero + k - 1)] + 1;
            std::int64_t y = x - k;
            while (x < n && y < m && a[at(x)] == b[at(y)]) {
                ++x;
                ++y;
            }
            furthest[at(zero + k)] = x;
            if (x < n || y < m) continue;
            // 終わりから戻りながら、同じ行の組を渡す。
            for (std::int64_t back = d; back >= 0; --back) {
                const auto& before = steps[at(back)];
                const auto value = [&](std::int64_t line) { return before[at(line + back + 1)]; };
                const std::int64_t line = x - y;
                const bool came_down =
                    line == -back || (line != back && value(line - 1) < value(line + 1));
                const std::int64_t from = came_down ? line + 1 : line - 1;
                const std::int64_t start_x = back == 0 ? 0 : value(from);
                const std::int64_t start_y = back == 0 ? 0 : start_x - from;
                while (x > start_x && y > start_y) {
                    --x;
                    --y;
                    keep(at(x), at(y));
                }
                x = start_x;
                y = start_y;
            }
            return true;
        }
    }
    return false;
}

} // namespace

std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        const std::size_t length = end == std::string_view::npos ? text.size() : end + 1;
        out.push_back(text.substr(0, length));
        text.remove_prefix(length);
    }
    return out;
}

std::vector<LineChange> diff_lines(Lines before, Lines after) {
    std::size_t head = 0;
    while (head < before.size() && head < after.size() && before[head] == after[head]) ++head;
    std::size_t tail = 0;
    while (tail < before.size() - head && tail < after.size() - head &&
           before[before.size() - 1 - tail] == after[after.size() - 1 - tail])
        ++tail;
    const Lines a = before.subspan(head, before.size() - head - tail);
    const Lines b = after.subspan(head, after.size() - head - tail);
    if (a.empty() && b.empty()) return {};

    std::vector<std::pair<std::size_t, std::size_t>> same;
    if (!shortest(a, b, [&](std::size_t i, std::size_t j) { same.emplace_back(i, j); }))
        return {{head, head + a.size(), head, head + b.size()}};
    std::ranges::reverse(same);
    same.emplace_back(a.size(), b.size());
    std::vector<LineChange> out;
    std::size_t i = 0;
    std::size_t j = 0;
    for (const auto& [x, y] : same) {
        if (x > i || y > j) out.push_back({head + i, head + x, head + j, head + y});
        i = x + 1;
        j = y + 1;
    }
    return out;
}

std::optional<Splice> merge_changes(std::string_view before, std::string_view after,
                                    std::span<const LineChange> chosen, std::string_view current) {
    if (chosen.empty()) return Splice{};
    const auto old_lines = split_lines(before);
    const auto new_lines = split_lines(after);
    const auto lines = split_lines(current);
    const auto others = diff_lines(old_lines, lines);
    // before の行を、current の行に直す。
    std::vector<std::pair<std::size_t, std::size_t>> places;
    for (const auto& change : chosen) {
        std::ptrdiff_t shift = 0;
        for (const auto& other : others) {
            const bool before_it = other.old_end <= change.old_begin;
            const bool after_it = other.old_begin >= change.old_end;
            // 同じ所への挿入どうしは、どちらが先か決められないので、当てない。
            const bool same_point = other.old_begin == other.old_end &&
                                    change.old_begin == change.old_end &&
                                    other.old_begin == change.old_begin;
            if ((!before_it && !after_it) || same_point) return std::nullopt;
            if (before_it)
                shift += static_cast<std::ptrdiff_t>(other.new_end - other.new_begin) -
                         static_cast<std::ptrdiff_t>(other.old_end - other.old_begin);
        }
        const auto moved = [&](std::size_t line) {
            return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(line) + shift);
        };
        places.emplace_back(moved(change.old_begin), moved(change.old_end));
    }
    const auto offset = [&](std::size_t line) {
        return line == 0 ? 0
                         : static_cast<std::size_t>(lines[line - 1].data() - current.data()) +
                               lines[line - 1].size();
    };
    Splice out{offset(places.front().first), offset(places.back().second), {}};
    std::size_t at = out.begin;
    for (std::size_t i = 0; i < chosen.size(); ++i) {
        out.text += current.substr(at, offset(places[i].first) - at);
        for (std::size_t line = chosen[i].new_begin; line < chosen[i].new_end; ++line)
            out.text += new_lines[line];
        at = offset(places[i].second);
    }
    return out;
}

} // namespace velox::editor
