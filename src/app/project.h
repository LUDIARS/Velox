// Domain: application
// 開いているプロジェクト。ファイルの一覧と、全体の検索の結果の一覧を持つ。
#pragma once
#include "velox/project/grep.h"
#include "velox/session/file_session.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class Project {
public:
    explicit Project(const session::Services& services) : services_(services) {}
    /// 一覧ができるたびに呼ぶ。
    std::function<void()> listed;
    ~Project() { cancel_.cancel(); }
    Project(const Project&) = delete;
    Project& operator=(const Project&) = delete;

    [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_; }
    [[nodiscard]] const std::shared_ptr<const project::FileList>& files() const noexcept {
        return files_;
    }
    void open(const std::filesystem::path& root);
    /// path を含むリポジトリを、まだ何も開いていなければ開く。
    void adopt(const std::filesystem::path& path);
    /// 一覧を作り直す。終わったら ready を呼ぶ。
    void refresh(std::function<void()> ready = {});

    /// 全体を探し、結果を out に書き足していく。unsaved は保存していない本文。
    void search(const search::Pattern& pattern, const std::string& title,
                const std::string& include, std::map<std::string, text::Text> unsaved,
                const std::shared_ptr<session::FileSession>& out, std::function<void()> changed);
    /// ほかで見つけた場所を、検索の結果と同じ形で out に書く。
    void list(const std::string& title, std::span<const project::FileHits> hits,
              const std::shared_ptr<session::FileSession>& out);
    [[nodiscard]] bool is_results(const session::FileSession& file) const noexcept {
        return results_.lock().get() == &file;
    }
    [[nodiscard]] std::shared_ptr<session::FileSession> results() const noexcept {
        return results_.lock();
    }
    /// 次 (forward が false なら前) の結果。端まで行ったら反対の端へ戻る。
    [[nodiscard]] std::optional<project::Location> step(bool forward);
    /// 一覧で直した行を、元のファイルに書く。
    void apply(std::function<void(const project::ApplySummary&)> done);
    /// 根からの相対の書き方。プロジェクトの外なら空。
    [[nodiscard]] std::string relative(const std::filesystem::path& path) const;

private:
    session::Services services_;
    std::filesystem::path root_;
    std::shared_ptr<const project::FileList> files_;
    base::CancelFlag cancel_;        // 一覧作り
    base::CancelFlag search_cancel_; // 検索
    std::weak_ptr<session::FileSession> results_;
    std::shared_ptr<const std::vector<project::Location>> locations_;
    std::size_t current_ = static_cast<std::size_t>(-1);
};

} // namespace velox::app
