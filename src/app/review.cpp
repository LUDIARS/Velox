// Domain: application
#include "review.h"

#include <algorithm>
#include <map>

namespace velox::app {
namespace {

constexpr std::size_t kContext = 3; // まとまりの前後に見せる行

} // namespace

std::shared_ptr<session::FileSession> Review::show(std::string title,
                                                   std::vector<Proposal> proposals) {
    title_ = std::move(title);
    std::ranges::replace(title_, '\n', ' ');
    proposals_ = std::move(proposals);
    hunks_.clear();
    for (std::size_t i = 0; i < proposals_.size(); ++i) {
        const auto before = editor::split_lines(proposals_[i].before);
        const auto after = editor::split_lines(proposals_[i].after);
        for (const auto& change : editor::diff_lines(before, after)) {
            // 前後に見せる行が重なるほど近い違いは、1 つにまとめる。
            if (!hunks_.empty() && hunks_.back().proposal == i &&
                change.old_begin <= hunks_.back().changes.back().old_end + 2 * kContext)
                hunks_.back().changes.push_back(change);
            else
                hunks_.push_back({.proposal = i, .changes = {change}});
        }
    }
    auto page = page_.lock();
    if (!page) {
        page = session::FileSession::scratch(services_, "AI の提案");
        page_ = page;
    }
    render();
    const std::size_t first = hunks_.empty() ? 0 : hunks_.front().begin;
    page->document().select(editor::Selection::caret(first));
    page->viewport().jump(page->document().text(), 0);
    return page;
}

void Review::render() {
    const auto page = page_.lock();
    if (!page) return;
    colors_.clear();
    bands_.clear();
    std::string out;
    const auto colored = [&](std::string_view text, syntax::Role role) {
        colors_.push_back({out.size(), out.size() + text.size(), role});
        out += text;
    };
    colored("# " + title_ +
                "\n# Ctrl+Enter でこのまとまりを採用、Ctrl+Shift+Enter ですべて採用、F4 で次へ\n",
            syntax::Role::Comment);
    std::size_t shown = static_cast<std::size_t>(-1);
    std::vector<std::string_view> before;
    std::vector<std::string_view> after;
    for (auto& hunk : hunks_) {
        const auto& proposal = proposals_[hunk.proposal];
        if (hunk.proposal != shown) {
            shown = hunk.proposal;
            before = editor::split_lines(proposal.before);
            after = editor::split_lines(proposal.after);
            out += "\n";
            colored(proposal.path +
                        (proposal.created ? " (新しいファイル。採用すると、すぐに作ります)" : "") +
                        "\n",
                    syntax::Role::Function);
        }
        const auto line = [&](char mark, std::string_view text, view::Band::Kind kind) {
            const std::size_t begin = out.size();
            out += mark;
            out += ' ';
            while (text.ends_with('\n') || text.ends_with('\r')) text.remove_suffix(1);
            out += text;
            out += '\n';
            if (kind != view::Band::Kind::None) bands_.push_back({begin, out.size() - 1, kind});
        };
        hunk.begin = out.size();
        const auto& first = hunk.changes.front();
        colored("@@ " + std::to_string(first.old_begin + 1) + " 行" +
                    (hunk.state == State::Adopted    ? "  採用済み"
                     : hunk.state == State::Conflict ? "  元の行が変わっているので、採用できません"
                                                     : "") +
                    "\n",
                hunk.state == State::Waiting ? syntax::Role::Preprocessor : syntax::Role::Comment);
        const bool live = hunk.state != State::Adopted;
        std::size_t at = first.old_begin - std::min(first.old_begin, kContext);
        for (const auto& change : hunk.changes) {
            for (; at < change.old_begin; ++at) line(' ', before[at], view::Band::Kind::None);
            for (; at < change.old_end; ++at)
                line('-', before[at], live ? view::Band::Kind::Removed : view::Band::Kind::None);
            for (std::size_t i = change.new_begin; i < change.new_end; ++i)
                line('+', after[i], live ? view::Band::Kind::Added : view::Band::Kind::None);
        }
        for (const std::size_t end = std::min(at + kContext, before.size()); at < end; ++at)
            line(' ', before[at], view::Band::Kind::None);
        hunk.end = out.size();
    }
    if (hunks_.empty()) out += "\n書き換える所はありませんでした\n";
    const auto caret = page->document().selection().head;
    page->start_output(out); // 続きを足さず、閉じもしないので、手では書き換えられない
    page->document().select(editor::Selection::caret(std::min(caret, out.size())));
}

bool Review::adopt(const std::vector<std::size_t>& indices, const Open& open) {
    if (indices.empty()) return true;
    auto& proposal = proposals_[hunks_[indices.front()].proposal];
    const auto mark = [&](State state) {
        for (const std::size_t i : indices) hunks_[i].state = state;
        return state == State::Adopted;
    };
    auto target = proposal.target.lock();
    if (!target) {
        target = open(proposal);
        proposal.target = target;
        if (proposal.created) return mark(target ? State::Adopted : State::Conflict);
    }
    if (!target || !target->complete()) return mark(State::Conflict);
    std::vector<editor::LineChange> changes;
    for (const std::size_t i : indices)
        changes.insert(changes.end(), hunks_[i].changes.begin(), hunks_[i].changes.end());
    auto& document = target->document();
    const auto splice =
        editor::merge_changes(proposal.before, proposal.after, changes, document.text().str());
    if (!splice) return mark(State::Conflict);
    document.break_undo_group();
    document.edit(splice->begin, splice->end, splice->text);
    document.break_undo_group();
    return mark(State::Adopted);
}

std::string Review::adopt_at_caret(const Open& open) {
    const auto page = page_.lock();
    if (!page) return {};
    const std::size_t caret = page->document().selection().head;
    const auto found = std::ranges::find_if(
        hunks_, [&](const Hunk& hunk) { return caret >= hunk.begin && caret < hunk.end; });
    if (found == hunks_.end()) return "採用するまとまりの中にカーソルを置いてください";
    if (found->state == State::Adopted) return "もう採用しています";
    const bool adopted = adopt({static_cast<std::size_t>(found - hunks_.begin())}, open);
    render();
    if (!adopted) return "元の行が変わっているので、採用できません";
    if (waiting() > 0) step(true);
    return {};
}

std::string Review::adopt_all(const Open& open) {
    std::map<std::size_t, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < hunks_.size(); ++i)
        if (hunks_[i].state == State::Waiting) groups[hunks_[i].proposal].push_back(i);
    std::size_t failed = 0;
    for (const auto& [proposal, indices] : groups) {
        if (adopt(indices, open)) continue;
        // まとめて当てられなければ、当てられるものだけを 1 つずつ当てる。
        for (const std::size_t i : indices)
            if (!adopt({i}, open)) ++failed;
    }
    render();
    return failed == 0
               ? std::string()
               : std::to_string(failed) + " か所は、元の行が変わっているので採用できませんでした";
}

void Review::step(bool forward) {
    const auto page = page_.lock();
    if (!page || hunks_.empty()) return;
    const std::size_t caret = page->document().selection().head;
    const std::size_t count = hunks_.size();
    std::size_t at = 0;
    if (forward) {
        while (at < count && hunks_[at].begin <= caret) ++at;
        at %= count;
        // 採用していないものがあれば、そこまで進む。
        for (std::size_t i = 0; i < count && hunks_[at].state != State::Waiting; ++i)
            at = (at + 1) % count;
    } else {
        at = count;
        while (at > 0 && hunks_[at - 1].begin >= caret) --at;
        at = (at + count - 1) % count;
    }
    page->document().select(editor::Selection::caret(hunks_[at].begin));
    page->viewport().center(page->document().text(), hunks_[at].begin);
}

std::size_t Review::waiting() const noexcept {
    return static_cast<std::size_t>(std::ranges::count(hunks_, State::Waiting, &Hunk::state));
}

} // namespace velox::app
