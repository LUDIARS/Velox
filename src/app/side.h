// Domain: application
// AI との会話の欄。会話の中身と、それを見せる画面を持つ。
#pragma once
#include "velox/project/files.h"
#include "velox/session/file_session.h"
#include "velox/syntax/token.h"
#include "velox/view/editor_view.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class Side {
public:
    explicit Side(const session::Services& services);

    bool open = false;
    bool focused = false;     // 会話の文字を選んでいる (入力欄ではなく)
    std::string input;        // 入力欄の中身
    std::string status;       // していること
    std::string context;      // 次の頼みと一緒に渡すもの
    std::string context_name; // それを人に見せる名前
    view::EditorView view;

    [[nodiscard]] session::FileSession& log() noexcept { return *log_; }
    [[nodiscard]] const std::vector<syntax::Span>& colors() const noexcept { return colors_; }
    void clear();
    void add_question(std::string_view text, std::string_view with);
    void add_answer(std::string_view part);
    void add_note(std::string_view text); // 誤りや、していることの記録
    /// 答えが終わった。中の path:行 を、開ける場所として塗る。
    void finish(const project::FileList* files);
    /// at にある、開ける場所。line は 1 始まり。
    [[nodiscard]] std::optional<std::pair<std::string, std::size_t>> link_at(std::size_t at) const;

private:
    struct Link {
        std::size_t begin = 0, end = 0;
        std::string path;
        std::size_t line = 0;
    };
    void append(std::string_view text, syntax::Role role);

    std::shared_ptr<session::FileSession> log_;
    std::vector<syntax::Span> colors_;
    std::vector<Link> links_;
    std::size_t answer_ = 0; // 答えの始まり
};

} // namespace velox::app
