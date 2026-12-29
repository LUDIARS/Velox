// Domain: application
// Markdown のプレビュー。編集中の本文を裏で HTML にし、変わったまとまりだけをページへ送る。
#pragma once
#include "velox/markdown/page.h"
#include "velox/platform/web_view.h"
#include "velox/session/file_session.h"
#include "velox/settings/settings.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class Preview {
public:
    using Languages = std::shared_ptr<const std::vector<settings::Language>>;
    struct Events {
        std::function<void(std::string)> open;   // リンクが押された
        std::function<void(std::string)> failed; // 画面に出せる文
        std::function<void()> scrolled;          // エディタの側を動かした
    };

    Preview(const session::Services& services, Events events)
        : services_(services), events_(std::move(events)) {}

    [[nodiscard]] bool is_open() const noexcept { return view_ != nullptr; }
    void open(const platform::Window& window, const std::shared_ptr<session::FileSession>& file,
              const settings::Theme& theme, const std::filesystem::path& root);
    void close();
    /// ブラウザーで開くための、1 枚のページを書き出して開く。
    void export_page(const std::shared_ptr<session::FileSession>& file,
                     const settings::Theme& theme, Languages languages);

    /// 見せているファイル。
    [[nodiscard]] std::shared_ptr<session::FileSession> file() const { return file_.lock(); }
    /// 別のファイルに替える。
    void follow(const std::shared_ptr<session::FileSession>& file,
                const std::filesystem::path& root);
    void set_theme(const settings::Theme& theme);
    void set_languages(Languages languages);
    void place(const platform::TextArea& area, bool visible);
    /// 本文が変わっていれば、少し待ってから作り直す。スクロールも合わせる。
    void update(base::Time now);
    /// update を次に呼ぶべき時刻。
    [[nodiscard]] std::optional<base::Time> due() const noexcept { return due_; }

private:
    void render();
    void send_blocks();
    void send_look();
    void on_message(const std::string& json);

    session::Services services_;
    Events events_;
    std::unique_ptr<platform::WebView> view_;
    std::uint64_t opened_ = 0; // 開いた回数
    bool ready_ = false;
    std::weak_ptr<session::FileSession> file_;
    std::string base_; // 画像などの相対の行き先の元
    markdown::Colors colors_;
    Languages languages_;
    std::uint64_t version_ = 0; // 作った、または作っている版
    std::optional<base::Time> due_;
    base::CancelFlag rendering_;
    std::vector<markdown::Block> blocks_, sent_;
    std::vector<std::size_t> lines_;
    std::optional<std::size_t> line_; // 最後に合わせた、エディタの上端の行
};

/// リンクの行き先のうち、プロジェクトの中のファイルを指すもの。無ければ空。
[[nodiscard]] std::filesystem::path linked_file(std::string_view target,
                                                const std::filesystem::path& from,
                                                const std::filesystem::path& root);

} // namespace velox::app
