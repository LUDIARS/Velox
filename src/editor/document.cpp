// Domain: editing
#include "velox/editor/document.h"

#include <lorica/contracts.hpp>

#include <algorithm>
#include <utility>

namespace velox::editor {
namespace {

constexpr std::size_t kMaxHistory = 10'000;

Change reversed(const Change& change) noexcept {
    return {change.begin, change.new_end, change.old_end};
}

} // namespace

Change merge(const Change& first, const Change& second) noexcept {
    const std::size_t begin = std::min(first.begin, second.begin);
    // first の後の版で見た終わりを、前の版と後の版の両方へ写す。
    const std::size_t middle_end = std::max(first.new_end, second.old_end);
    return {begin, middle_end - first.new_end + first.old_end,
            middle_end - second.old_end + second.new_end};
}

std::size_t shifted(std::size_t at, const Change& change) noexcept {
    if (at <= change.begin) return at;
    if (at < change.old_end) return std::min(at, change.new_end);
    return at - change.old_end + change.new_end;
}

void Document::adopt(text::Text text, const Change& change) {
    text_ = std::move(text);
    last_change_ = change;
    ++version_;
    recent_[version_ % recent_.size()] = change;
}

std::optional<Change> Document::changes_since(std::uint64_t version) const noexcept {
    if (version == 0 || version >= version_ || version_ - version > recent_.size())
        return std::nullopt;
    Change change = recent_[(version + 1) % recent_.size()];
    for (std::uint64_t next = version + 2; next <= version_; ++next)
        change = merge(change, recent_[next % recent_.size()]);
    return change;
}

void Document::edit(std::size_t begin, std::size_t end, std::string_view replacement,
                    EditKind kind) {
    edit(begin, end, replacement, kind, Selection::caret(begin + replacement.size()));
}

void Document::edit(std::size_t begin, std::size_t end, std::string_view replacement, EditKind kind,
                    Selection after) {
    LORICA_PRE(begin <= end && end <= text_.size());
    if (begin == end && replacement.empty()) return;
    const Change change{begin, end, begin + replacement.size()};
    const bool line_break = replacement.find('\n') != std::string_view::npos;
    const bool joins = grouping_ && kind == group_kind_ && kind != EditKind::Other &&
                       !undo_.empty() && !line_break;
    if (joins) {
        undo_.back().change = merge(undo_.back().change, change);
    } else {
        if (undo_.size() == kMaxHistory)
            undo_.erase(undo_.begin(), undo_.begin() + kMaxHistory / 10);
        undo_.push_back({text_, selection_, change});
    }
    redo_.clear();
    group_kind_ = kind;
    grouping_ = !line_break;
    adopt(text_.replace(begin, end, replacement), change);
    selection_ = after;
    LORICA_CONTRACT_ASSERT(after.end() <= text_.size());
}

void Document::select(Selection selection) noexcept {
    LORICA_PRE(selection.end() <= text_.size());
    if (selection == selection_) return;
    selection_ = selection;
    grouping_ = false;
}

bool Document::undo() {
    if (undo_.empty()) return false;
    Step step = std::move(undo_.back());
    undo_.pop_back();
    redo_.push_back({text_, selection_, step.change});
    adopt(step.text, reversed(step.change));
    selection_ = step.selection;
    grouping_ = false;
    return true;
}

bool Document::redo() {
    if (redo_.empty()) return false;
    Step step = std::move(redo_.back());
    redo_.pop_back();
    undo_.push_back({text_, selection_, step.change});
    adopt(step.text, step.change);
    selection_ = step.selection;
    grouping_ = false;
    return true;
}

void Document::replace_versions(const std::function<text::Text(const text::Text&)>& same_content) {
    const bool clean = !modified();
    text::Text saved = clean ? text::Text() : same_content(saved_);
    const auto move_steps = [&](std::vector<Step>& steps) {
        for (auto& step : steps)
            step.text = !clean && step.text.same_version(saved_) ? saved : same_content(step.text);
    };
    move_steps(undo_);
    move_steps(redo_);
    text_ = same_content(text_);
    saved_ = clean ? text_ : std::move(saved);
}

void Document::adopt_counts() {
    replace_versions([](const text::Text& text) { return text.with_counts(); });
}

void Document::rebase(const std::shared_ptr<text::Storage>& storage) {
    replace_versions([&](const text::Text& text) { return text.rebased(storage); });
}

void Document::reset(text::Text text) {
    const Change change{0, text_.size(), text.size()};
    adopt(std::move(text), change);
    saved_ = text_;
    undo_.clear();
    redo_.clear();
    grouping_ = false;
    selection_ = {std::min(selection_.anchor, text_.size()),
                  std::min(selection_.head, text_.size())};
}

} // namespace velox::editor
