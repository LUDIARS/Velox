// Domain: application
#include "find.h"

#include "text_format.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace velox::app {

void Find::close() {
    open_ = false;
    cancel_.cancel();
    running_ = false;
    searched_.reset();
    found_ = {};
    ticks_.clear();
    step_when_ready_.reset();
}

void Find::set_query(search::Query query) {
    if (query == query_ && (pattern_ || error_)) return;
    query_ = std::move(query);
    ++generation_;
    pattern_.reset();
    error_.reset();
    step_when_ready_.reset();
    if (query_.text.empty()) return;
    auto compiled = search::Pattern::compile(query_);
    if (compiled)
        pattern_ = std::move(*compiled);
    else
        error_ = std::move(compiled.error());
}

bool Find::ready(const session::FileSession& file) const noexcept {
    return !running_ && searched_.lock().get() == &file && version_ == file.document().version() &&
           searched_generation_ == generation_;
}

void Find::refresh(const std::shared_ptr<session::FileSession>& file) {
    const auto version = file->document().version();
    if (!open_ ||
        (searched_.lock() == file && version_ == version && searched_generation_ == generation_))
        return;
    cancel_.cancel();
    searched_ = file;
    version_ = version;
    searched_generation_ = generation_;
    if (!pattern_) {
        running_ = false;
        found_ = {};
        ticks_.clear();
        return;
    }
    cancel_ = {};
    running_ = true;
    services_.pool.submit(base::Priority::High, [this, text = file->document().text(),
                                                 pattern = *pattern_, cancel = cancel_,
                                                 &services = services_] {
        auto found =
            std::make_shared<search::Found>(search::find_all(text, pattern, services.pool, cancel));
        if (found->cancelled) return;
        // 画面の高さより細かい印は見分けられないので、位置をまとめる。
        auto ticks = std::make_shared<std::vector<float>>();
        constexpr float kSteps = 2000;
        float last = -1;
        for (const auto& match : found->matches) {
            const float at =
                std::floor(static_cast<float>(static_cast<double>(match.begin) /
                                              static_cast<double>(text.size()) * kSteps)) /
                kSteps;
            if (at != last) ticks->push_back(at);
            last = at;
        }
        services.mailbox.post([this, found, ticks, cancel] {
            if (cancel.cancelled()) return;
            running_ = false;
            found_ = std::move(*found);
            ticks_ = std::move(*ticks);
            if (const auto forward = std::exchange(step_when_ready_, std::nullopt))
                if (const auto target = searched_.lock()) step(*target, *forward);
        });
    });
}

std::vector<view::Mark> Find::marks(const session::FileSession& file, std::size_t begin,
                                    std::size_t end) const {
    std::vector<view::Mark> out;
    if (!open_ || !pattern_) return out;
    const auto selection = file.document().selection();
    for (const auto& match : search::find_lines(file.document().text(), *pattern_, begin, end))
        out.push_back({match.begin, match.end,
                       match.begin == selection.begin() && match.end == selection.end()});
    return out;
}

std::string Find::status(const session::FileSession& file) const {
    if (query_.text.empty()) return {};
    if (error_) return error_->message;
    if (!ready(file)) return "探しています";
    const auto& matches = found_.matches;
    if (matches.empty()) return "見つかりません";
    const std::string total = grouped(matches.size()) + (found_.truncated ? " 件以上" : " 件");
    const auto selection = file.document().selection();
    const auto current =
        std::ranges::lower_bound(matches, selection.begin(), {}, &search::Match::begin);
    if (current == matches.end() || current->begin != selection.begin() ||
        current->end != selection.end())
        return total;
    return grouped(static_cast<std::size_t>(current - matches.begin()) + 1) + " / " + total;
}

void Find::step(session::FileSession& file, bool forward) {
    if (!pattern_) return;
    if (!ready(file)) {
        step_when_ready_ = forward;
        return;
    }
    if (found_.matches.empty()) return;
    const auto selection = file.document().selection();
    // 選んでいる一致の、次か前へ進む。
    const auto& match = found_.matches[search::nearest(
        found_.matches, forward ? selection.end() : selection.begin(), forward)];
    file.document().select({match.begin, match.end});
    file.viewport().reveal(file.document().text(), match.begin);
    file.viewport().reveal(file.document().text(), match.end);
}

void Find::replace_one(session::FileSession& file) {
    if (!pattern_ || !ready(file)) return;
    auto& document = file.document();
    const auto selection = document.selection();
    const search::Match selected{selection.begin(), selection.end()};
    if (std::ranges::binary_search(found_.matches, selected.begin, {}, &search::Match::begin)) {
        const std::vector<search::Match> one{selected};
        const auto rewrite = search::replace_all(document.text(), *pattern_, one, replacement);
        document.edit(selected.begin, selected.end, rewrite.replacement);
        const std::size_t after = selected.begin + rewrite.replacement.size();
        document.select(editor::Selection::caret(after));
        step_when_ready_ = true; // 数え直してから次へ進む
        return;
    }
    step(file, true);
}

void Find::replace_all(const std::shared_ptr<session::FileSession>& file,
                       std::function<void(std::size_t)> done) {
    if (!pattern_) return;
    // 編集を大きくしすぎないよう、件数の上限を越えたら残りは次の「すべて置換」に回す。
    services_.pool.submit(base::Priority::High, [text = file->document().text(),
                                                 version = file->document().version(),
                                                 pattern = *pattern_, replacement = replacement,
                                                 weak = std::weak_ptr(file), done = std::move(done),
                                                 &services = services_] {
        const auto found = search::find_all(text, pattern, services.pool, {});
        auto rewrite = std::make_shared<search::Rewrite>(
            search::replace_all(text, pattern, found.matches, replacement));
        services.mailbox.post([rewrite, version, weak, done] {
            const auto target = weak.lock();
            if (!target || target->document().version() != version) return;
            if (rewrite->count > 0) {
                auto& document = target->document();
                const editor::Change change{rewrite->change.begin, rewrite->change.old_end,
                                            rewrite->change.begin + rewrite->replacement.size()};
                const std::size_t caret =
                    std::min(editor::shifted(document.selection().head, change), change.new_end);
                document.edit(change.begin, change.old_end, rewrite->replacement,
                              editor::EditKind::Other, editor::Selection::caret(caret));
                target->viewport().reveal(document.text(), caret);
            }
            done(rewrite->count);
        });
    });
}

void Find::remember() {
    if (query_.text.empty() || !pattern_) return;
    std::erase(history_, query_);
    history_.insert(history_.begin(), query_);
    if (history_.size() > 50) history_.pop_back();
}

} // namespace velox::app
