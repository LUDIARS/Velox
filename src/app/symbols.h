// Domain: application
// 開いているプロジェクトの記号の索引と、移動の履歴。
#pragma once
#include "velox/analysis/index.h"
#include "velox/session/file_session.h"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only (裏の仕事の結果は Mailbox を通して届く)
class Symbols {
public:
    explicit Symbols(const session::Services& services) : services_(services) {}
    ~Symbols() { cancel_.cancel(); }
    Symbols(const Symbols&) = delete;
    Symbols& operator=(const Symbols&) = delete;

    /// 索引に入れる拡張子。文法のある言語のもの。
    void set_extensions(std::vector<std::string> extensions) {
        extensions_ = std::move(extensions);
    }
    /// 一覧に合わせて索引を作り直す。作っている間に来た分は、終わってからまとめて行う。
    void update(const std::shared_ptr<const project::FileList>& files);

    /// 今の索引。まだ無ければ null。
    [[nodiscard]] const analysis::IndexPtr& index() const noexcept { return index_; }
    /// 初めての索引を作っている間は true。
    [[nodiscard]] bool building() const noexcept { return running_ && !index_; }

    /// query に近いものを裏で探し、いちばん新しい頼みの結果だけを done に渡す。
    void search(const std::string& query, std::size_t limit,
                std::function<void(std::vector<analysis::Place>)> done);

private:
    session::Services services_;
    std::vector<std::string> extensions_;
    std::filesystem::path root_;
    analysis::IndexPtr index_;
    std::shared_ptr<const project::FileList> next_; // 作り終わったら続けて行う一覧
    base::CancelFlag cancel_;
    base::CancelFlag search_cancel_;
    bool running_ = false;
};

/// 移動した跡。
/// Thread-safety: main-thread-only
class History {
public:
    struct Spot {
        std::weak_ptr<session::FileSession> file;
        std::filesystem::path path;
        std::size_t at = 0;
    };
    /// 今いる所を覚える。先へ進む分は消える。
    void push(Spot spot);
    /// 前か次の場所。here は今いる所で、戻るときに先の側へ覚える。
    [[nodiscard]] std::optional<Spot> move(bool forward, Spot here);

private:
    static constexpr std::size_t kMost = 100;
    std::vector<Spot> back_, ahead_;
};

} // namespace velox::app
