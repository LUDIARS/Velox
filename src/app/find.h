// Domain: application
// ファイル内の検索の状態。式と編集中の版に合わせて、裏で一致を数え直す。
#pragma once
#include "velox/search/finder.h"
#include "velox/session/file_session.h"
#include "velox/view/editor_view.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class Find {
public:
    explicit Find(const session::Services& services) : services_(services) {}

    [[nodiscard]] bool is_open() const noexcept { return open_; }
    void open() noexcept { open_ = true; }
    void close();

    [[nodiscard]] const search::Query& query() const noexcept { return query_; }
    void set_query(search::Query query);
    std::string replacement;

    /// 式か本文が変わっていたら数え直す。毎フレーム呼ぶ。
    void refresh(const std::shared_ptr<session::FileSession>& file);
    /// [begin, end) の強調。数え直しを待たず、その場で探す。
    [[nodiscard]] std::vector<view::Mark> marks(const session::FileSession& file, std::size_t begin,
                                                std::size_t end) const;
    /// スクロールバーに出す、一致のある位置 (本文の中の割合)。
    [[nodiscard]] const std::vector<float>& ticks() const noexcept { return ticks_; }
    [[nodiscard]] std::string status(const session::FileSession& file) const;
    [[nodiscard]] bool failed() const noexcept { return error_.has_value(); }

    /// 次 (forward が false なら前) の一致を選ぶ。まだ数え終わっていなければ、終わってから選ぶ。
    void step(session::FileSession& file, bool forward);
    /// 選んでいる一致を置き換えて、次へ進む。
    void replace_one(session::FileSession& file);
    /// すべて置き換える。done には置き換えた数を渡す。
    void replace_all(const std::shared_ptr<session::FileSession>& file,
                     std::function<void(std::size_t)> done);

    /// 使った式を覚える。新しいものが先。
    void remember();
    [[nodiscard]] const std::vector<search::Query>& history() const noexcept { return history_; }

private:
    [[nodiscard]] bool ready(const session::FileSession& file) const noexcept;

    session::Services services_;
    search::Query query_;
    std::optional<search::Pattern> pattern_;
    std::optional<search::PatternError> error_;
    std::weak_ptr<session::FileSession> searched_; // found_ がどの本文のものか
    std::uint64_t version_ = 0;
    std::uint64_t generation_ = 0; // 式が変わるたびに増える
    std::uint64_t searched_generation_ = 0;
    bool running_ = false;
    base::CancelFlag cancel_;
    search::Found found_;
    std::vector<float> ticks_;
    std::optional<bool> step_when_ready_;
    std::vector<search::Query> history_;
    bool open_ = false;
};

} // namespace velox::app
