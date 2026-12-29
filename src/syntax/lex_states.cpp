// Domain: syntax
#include "velox/syntax/lex_states.h"

#include <algorithm>
#include <string>
#include <utility>

namespace velox::syntax {
namespace {

/// from から約 kSpacing 先の、行の始まり。
std::size_t next_start(const text::Text& text, std::size_t from) {
    const std::size_t size = text.size();
    if (size - from <= LexStates::kSpacing) return size;
    const std::size_t near = from + LexStates::kSpacing;
    const std::size_t limit = std::min(size, near + LexStates::kSpacing);
    const std::size_t newline = text.find_newline(near, limit);
    return newline == text::Text::npos ? limit : newline + 1;
}

} // namespace

void LexStates::reset() { *this = {}; }

void LexStates::apply(const editor::Change& change) {
    std::erase_if(marks_, [&](const Mark& mark) {
        return mark.at > change.begin && mark.at <= change.old_end;
    });
    const auto after = std::ranges::upper_bound(marks_, change.begin, {}, &Mark::at);
    for (auto it = after; it != marks_.end(); ++it)
        it->at = it->at - change.old_end + change.new_end;
    const auto last = static_cast<std::size_t>(after - marks_.begin()) - 1;
    clean_ = std::min(clean_, last);
    dirty_end_ = std::max(change.new_end, editor::shifted(dirty_end_, change));
}

bool LexStates::advance(const text::Text& text, const LexerRules& rules, std::size_t budget) {
    std::string scratch;
    std::size_t done = 0;
    while (!complete(text)) {
        if (done >= budget) return false;
        const std::size_t begin = marks_[clean_].at;
        const bool known =
            clean_ + 1 < marks_.size() && marks_[clean_ + 1].at - begin <= 2 * kSpacing;
        const std::size_t end = known ? marks_[clean_ + 1].at : next_start(text, begin);
        LexState state = marks_[clean_].state;
        lex(text.view(begin, end, scratch), rules, state, begin, nullptr);
        done += end - begin;
        if (!known) {
            marks_.insert(marks_.begin() + static_cast<std::ptrdiff_t>(clean_) + 1,
                          Mark{end, std::move(state)});
        } else if (marks_[clean_ + 1].state == state && end >= dirty_end_) {
            clean_ = marks_.size() - 1; // ここから先は編集の前と同じ
            dirty_end_ = 0;
            continue;
        } else {
            marks_[clean_ + 1].state = std::move(state);
        }
        ++clean_;
    }
    dirty_end_ = 0;
    return true;
}

LexStates::Mark LexStates::before(const text::Text& text, std::size_t at) const {
    const auto after = std::ranges::upper_bound(marks_, at, {}, &Mark::at);
    const Mark& mark = *(after - 1);
    if (at - mark.at <= 2 * kSpacing) return mark;
    constexpr std::size_t kGuess = 4096;
    const std::size_t from = text.find_newline(at - kGuess, at);
    return {.at = from == text::Text::npos ? at : from + 1, .state = {}};
}

} // namespace velox::syntax
