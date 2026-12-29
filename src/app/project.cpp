// Domain: application
#include "project.h"

#include "text_format.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

namespace velox::app {

void Project::open(const std::filesystem::path& root) {
    if (root == root_) return;
    root_ = root;
    files_.reset();
    refresh();
}

void Project::adopt(const std::filesystem::path& path) {
    if (!root_.empty()) return;
    if (auto root = project::find_root(path); !root.empty()) open(root);
}

void Project::refresh(std::function<void()> ready) {
    if (root_.empty()) return;
    cancel_.cancel();
    cancel_ = {};
    services_.pool.submit(base::Priority::Low, [this, root = root_, cancel = cancel_,
                                                &services = services_, ready = std::move(ready)] {
        auto files = std::make_shared<const project::FileList>(
            project::list_files(root, services.pool, cancel));
        services.mailbox.post([this, files, cancel, ready] {
            if (cancel.cancelled()) return;
            files_ = files;
            if (listed) listed();
            if (ready) ready();
        });
    });
}

std::string Project::relative(const std::filesystem::path& path) const {
    if (root_.empty() || path.empty()) return {};
    const auto inside = path.lexically_relative(root_);
    if (inside.empty() || *inside.begin() == "..") return {};
    std::string out = base::path_to_utf8(inside);
    std::ranges::replace(out, '\\', '/');
    return out;
}

void Project::search(const search::Pattern& pattern, const std::string& title,
                     const std::string& include, std::map<std::string, text::Text> unsaved,
                     const std::shared_ptr<session::FileSession>& out,
                     std::function<void()> changed) {
    search_cancel_.cancel();
    search_cancel_ = {};
    results_ = out;
    locations_.reset();
    current_ = static_cast<std::size_t>(-1);
    out->start_output("# 検索: " + title + "\n\n");
    services_.pool.submit(
        base::Priority::High, [this, pattern, include, root = root_, unsaved = std::move(unsaved),
                               weak = std::weak_ptr(out), cancel = search_cancel_,
                               &services = services_, changed = std::move(changed)] {
            const auto started = base::Clock::now();
            // 一覧が古いと新しいファイルを見落とすので、毎回たどり直す。
            const auto files = project::list_files(root, services.pool, cancel);
            const auto deliver = [&](std::string text) {
                services.mailbox.post([weak, cancel, changed, text = std::move(text)] {
                    const auto target = weak.lock();
                    if (!target || cancel.cancelled()) return;
                    target->append_output(text);
                    changed();
                });
            };
            // 見つかった分から順に見せる。少しずつまとめて、画面を作り直す回数を抑える。
            std::string waiting;
            auto sent = started;
            const auto summary =
                project::grep(files, pattern, {.include = include}, unsaved, services.pool, cancel,
                              [&](const project::FileHits& hits) {
                                  waiting += project::format_hits(hits);
                                  const auto now = base::Clock::now();
                                  if (base::elapsed_ms(sent, now) < 30) return;
                                  sent = now;
                                  deliver(std::exchange(waiting, {}));
                              });
            if (cancel.cancelled()) return;
            const auto spent = static_cast<int>(base::elapsed_ms(started));
            waiting += "# " + grouped(summary.lines) + " 行、" + grouped(summary.files) +
                       " ファイル (" + grouped(summary.searched) + " ファイルを " +
                       std::to_string(spent) + "ms で調べました)" +
                       (summary.truncated ? "。多すぎるので、ここまでにしました" : "") + "\n";
            deliver(std::move(waiting));
            services.mailbox.post([this, weak, cancel, changed] {
                const auto target = weak.lock();
                if (!target || cancel.cancelled()) return;
                target->finish_output();
                locations_ = std::make_shared<const std::vector<project::Location>>(
                    project::parse_results(target->document().text().str()));
                changed();
            });
        });
}

void Project::list(const std::string& title, std::span<const project::FileHits> hits,
                   const std::shared_ptr<session::FileSession>& out) {
    search_cancel_.cancel();
    search_cancel_ = {};
    results_ = out;
    current_ = static_cast<std::size_t>(-1);
    std::string text = "# " + title + "\n\n";
    std::size_t lines = 0;
    for (const auto& file : hits) {
        text += project::format_hits(file);
        lines += file.hits.size();
    }
    text += "# " + grouped(lines) + " 行、" + grouped(hits.size()) + " ファイル\n";
    out->start_output(text);
    out->finish_output();
    locations_ =
        std::make_shared<const std::vector<project::Location>>(project::parse_results(text));
}

std::optional<project::Location> Project::step(bool forward) {
    if (!locations_ || locations_->empty()) return std::nullopt;
    const std::size_t count = locations_->size();
    if (current_ >= count)
        current_ = forward ? 0 : count - 1;
    else
        current_ = forward ? (current_ + 1) % count : (current_ + count - 1) % count;
    return (*locations_)[current_];
}

void Project::apply(std::function<void(const project::ApplySummary&)> done) {
    const auto target = results_.lock();
    if (!target || !locations_) return;
    services_.pool.submit(
        base::Priority::High,
        [this, text = target->document().text(), original = locations_, root = root_,
         weak = results_, &services = services_, done = std::move(done)] {
            auto edited = std::make_shared<const std::vector<project::Location>>(
                project::parse_results(text.str()));
            auto summary = std::make_shared<const project::ApplySummary>(
                project::apply_edits(root, *original, *edited));
            services.mailbox.post([this, text, edited, summary, weak, done] {
                if (const auto applied = weak.lock(); applied && summary->conflicts.empty()) {
                    applied->document().mark_saved(text);
                    locations_ = edited;
                }
                done(*summary);
            });
        });
}

} // namespace velox::app
