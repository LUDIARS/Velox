// Domain: application
// AI の提案。書き換えを差分の一覧として 1 つのタブに見せ、まとまりごとに採用できるようにする。
#pragma once
#include "velox/editor/diff.h"
#include "velox/session/file_session.h"
#include "velox/syntax/token.h"
#include "velox/view/editor_view.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace velox::app {

/// 1 つのファイルへの提案。
struct Proposal {
    std::string path;                           // 見せる名前。プロジェクトの中なら、根からの相対
    std::weak_ptr<session::FileSession> target; // 開いている本文。無ければ path で開く
    std::string before, after;
    bool created = false;
};

/// Thread-safety: main-thread-only
class Review {
public:
    /// path のファイルを開いて返す。開けなければ null。created なら、after の中身で新しく作る。
    using Open = std::function<std::shared_ptr<session::FileSession>(const Proposal&)>;

    explicit Review(const session::Services& services) : services_(services) {}

    /// 提案を入れ替え、一覧のタブを返す。
    [[nodiscard]] std::shared_ptr<session::FileSession> show(std::string title,
                                                             std::vector<Proposal> proposals);
    [[nodiscard]] bool is_review(const session::FileSession& file) const noexcept {
        return page_.lock().get() == &file;
    }
    /// カーソルのあるまとまりを採用する。返すのは、画面に出す文 (うまくいけば空)。
    std::string adopt_at_caret(const Open& open);
    /// 残りをすべて採用する。
    std::string adopt_all(const Open& open);
    /// 次 (forward が false なら前) のまとまりへカーソルを動かす。
    void step(bool forward);
    /// まだ採用していないまとまりの数。
    [[nodiscard]] std::size_t waiting() const noexcept;

    [[nodiscard]] const std::vector<syntax::Span>& colors() const noexcept { return colors_; }
    [[nodiscard]] const std::vector<view::Band>& bands() const noexcept { return bands_; }

private:
    enum class State : std::uint8_t { Waiting, Adopted, Conflict };
    struct Hunk {
        std::size_t proposal = 0;
        std::vector<editor::LineChange> changes; // 近くにまとまったもの
        State state = State::Waiting;
        std::size_t begin = 0, end = 0; // 一覧の中の範囲
    };
    /// indices のまとまり (同じ提案のもの) を 1 回の編集で当てる。
    bool adopt(const std::vector<std::size_t>& indices, const Open& open);
    void render();

    session::Services services_;
    std::weak_ptr<session::FileSession> page_;
    std::string title_;
    std::vector<Proposal> proposals_;
    std::vector<Hunk> hunks_;
    std::vector<syntax::Span> colors_;
    std::vector<view::Band> bands_;
};

} // namespace velox::app
