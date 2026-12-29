// Domain: application
// 開いているファイルの出し入れ、保存、閉じる前の確認。
#include "app.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <thread>
#include <utility>

namespace velox::app {

void App::activate(std::size_t index) {
    active_ = std::min(index, files_.size() - 1);
    if (preview_.is_open() && appearance_.language(file()).name == "Markdown")
        preview_.follow(files_[active_], project_.root());
    preedit_ = {};
    cursor_.forget_column();
    dirty_ = true;
}

void App::add(std::shared_ptr<session::FileSession> file) {
    files_.push_back(std::move(file));
    activate(files_.size() - 1);
}

bool App::open(const std::filesystem::path& path) {
    std::error_code ignored;
    const auto absolute = std::filesystem::absolute(path, ignored);
    const auto& wanted = ignored ? path : absolute;
    for (std::size_t i = 0; i < files_.size(); ++i) {
        std::error_code error;
        if (files_[i]->path() == wanted ||
            (!files_[i]->path().empty() &&
             std::filesystem::equivalent(files_[i]->path(), wanted, error))) {
            activate(i);
            return true;
        }
    }
    auto file = session::FileSession::open(wanted, services_);
    if (!file) {
        show_notice(ui::Tone::Bad, base::path_to_utf8(path) + " を開けません: " +
                                       std::string(text::to_string(file.error())));
        return false;
    }
    // 何も書いていない無題の本文は、開いたファイルに置き換える。
    const bool replaces = files_.size() == 1 && files_[0]->path().empty() &&
                          !files_[0]->modified() && files_[0]->document().text().empty();
    if (replaces) files_.clear();
    add(std::move(*file));
    project_.adopt(wanted);
    return true;
}

void App::replace_active(const std::filesystem::path& path) {
    auto file = session::FileSession::open(path, services_);
    if (!file) return;
    if (files_.empty())
        files_.push_back(std::move(*file));
    else
        files_[active_] = std::move(*file);
    activate(active_);
}

void App::save_active(bool choose_path, std::function<void()> after) {
    if (project_.is_results(file())) {
        apply_results();
        return;
    }
    const auto saved = files_[active_];
    auto path = saved->path();
    if (choose_path || path.empty()) {
        const auto chosen =
            window_.ask_save(path.empty() ? base::path_from_utf8(saved->name() + ".txt") : path);
        if (!chosen) return;
        path = *chosen;
    }
    saved->save(path, [this, path,
                       after = std::move(after)](const std::expected<void, std::string>& result) {
        dirty_ = true;
        if (!result) {
            show_notice(ui::Tone::Bad, base::path_to_utf8(path.filename()) +
                                           " を保存できません: " + result.error());
            return;
        }
        notice_.reset();
        // 設定ファイルを保存したら、待たずに反映する。
        std::error_code error;
        if (std::filesystem::equivalent(path, appearance_.file(), error)) reload_settings();
        // 索引を新しくする。
        if (!project_.relative(path).empty()) project_.refresh();
        if (after) after();
    });
}

void App::remove(std::size_t index) {
    if (!files_[index]->path().empty()) servers_.closed(files_[index]->path());
    files_.erase(files_.begin() + static_cast<std::ptrdiff_t>(index));
    if (files_.empty()) files_.push_back(session::FileSession::untitled(services_, untitled_ = 1));
    activate(index < active_ || active_ == files_.size() ? active_ - (active_ > 0 ? 1 : 0)
                                                         : active_);
}

ui::Notice::Button App::answer(std::string label, std::function<void()> action) {
    return {std::move(label), [this, action = std::move(action)] {
                deferred_.emplace_back([this, action] {
                    notice_.reset();
                    action();
                });
            }};
}

void App::request_close(std::size_t index) {
    if (index >= files_.size()) return;
    const auto closing = files_[index];
    if (!closing->modified()) {
        remove(index);
        return;
    }
    activate(index);
    const auto drop = [this, weak = std::weak_ptr(closing)] {
        const auto found = std::ranges::find(files_, weak.lock());
        if (found != files_.end()) remove(static_cast<std::size_t>(found - files_.begin()));
    };
    show_notice(ui::Tone::Warning, closing->name() + " には保存していない変更があります",
                {answer("保存して閉じる", [this, drop] { save_active(false, drop); }),
                 answer("保存せずに閉じる", drop), answer("やめる", [] {})});
}

void App::request_quit() {
    const auto unsaved =
        std::ranges::find_if(files_, [](const auto& file) { return file->modified(); });
    if (unsaved == files_.end()) {
        // 保存の途中なら、書き終わってから終わる。
        if (std::ranges::any_of(files_, [](const auto& file) { return file->saving(); })) {
            pool_.submit(base::Priority::Low, [this] {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                mailbox_.post([this] { request_quit(); });
            });
            return;
        }
        quit_ = true;
        return;
    }
    activate(static_cast<std::size_t>(unsaved - files_.begin()));
    show_notice(
        ui::Tone::Warning, file().name() + " には保存していない変更があります",
        {answer("保存して終わる", [this] { save_active(false, [this] { request_quit(); }); }),
         answer("保存せずに終わる", [this] { quit_ = true; }), answer("やめる", [] {})});
}

void App::disk_changed(const std::shared_ptr<session::FileSession>& changed,
                       session::FileSession::Disk disk) {
    dirty_ = true;
    if (disk == session::FileSession::Disk::Missing) {
        show_notice(ui::Tone::Warning,
                    changed->name() + " はディスクから無くなりました。保存すると作り直します");
        return;
    }
    const auto reload = [this, changed] {
        if (const auto done = changed->reload(); !done)
            show_notice(ui::Tone::Bad, changed->name() + " を読み直せません: " +
                                           std::string(text::to_string(done.error())));
    };
    if (!changed->modified()) {
        reload();
        return;
    }
    show_notice(
        ui::Tone::Warning,
        changed->name() + " は外で書き換えられました。こちらにも保存していない変更があります",
        {answer("読み直す", reload), answer("こちらを残す", [] {})});
}

} // namespace velox::app
