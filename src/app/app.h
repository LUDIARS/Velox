// Domain: application
// アプリ全体。ウィンドウの出来事を操作に直し、変わったときだけ 1 フレーム描く。
#pragma once
#include "appearance.h"
#include "colors.h"
#include "find.h"
#include "options.h"
#include "project.h"
#include "symbols.h"
#include "velox/base/jobs.h"
#include "velox/platform/window.h"
#include "velox/render/renderer.h"
#include "velox/session/cursor.h"
#include "velox/session/file_session.h"
#include "velox/settings/command.h"
#include "velox/ui/chrome.h"
#include "velox/ui/find_bar.h"
#include "velox/ui/palette.h"
#include "velox/ui/panel.h"
#include "velox/view/editor_view.h"

#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class App {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<App>, std::string> create(
        const Options& options);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    /// ウィンドウが閉じるまで動かす。
    [[nodiscard]] std::expected<void, std::string> run();

    // 計測のための口。
    [[nodiscard]] std::expected<render::FrameReport, std::string> draw();
    void step(bool wait);
    bool open(const std::filesystem::path& path);
    void replace_active(const std::filesystem::path& path);
    void handle(const platform::Event& event);
    void execute(settings::Command command);
    [[nodiscard]] session::FileSession& file() noexcept { return *files_[active_]; }
    [[nodiscard]] bool quitting() const noexcept { return quit_; }

private:
    App(const Options& options, platform::Window window);

    // app.cpp
    void apply_settings();
    void watch_disk(base::Time now);
    void reload_settings();
    void show_notice(ui::Tone tone, std::string text, std::vector<ui::Notice::Button> buttons = {});
    void update_title();
    [[nodiscard]] ui::Extent extent() const;

    // frame.cpp
    [[nodiscard]] ui::Chrome chrome();
    void declare(const ui::Extent& extent, ui::Margins& margins);
    /// 1 フレームに入力がいくつも届いたとき、前の入力で変わった部品を、次の入力の前に並べ直す。
    /// 並べ直さないと、入力欄は古い値に文字を足し、閉じた欄や開いたばかりの欄にも合わない。
    void refresh_panel();
    [[nodiscard]] std::string position_text();

    // files.cpp
    /// 押すと知らせを消して action を行うボタン。
    [[nodiscard]] ui::Notice::Button answer(std::string label, std::function<void()> action);
    void activate(std::size_t index);
    void add(std::shared_ptr<session::FileSession> file);
    void save_active(bool choose_path, std::function<void()> after = {});
    void request_close(std::size_t index);
    void remove(std::size_t index);
    void request_quit();
    void disk_changed(const std::shared_ptr<session::FileSession>& file,
                      session::FileSession::Disk disk);

    // navigate.cpp
    void go_to_definition();
    void find_references();
    void open_symbol_palette();
    void open_outline_palette();
    void open_overview();
    /// path は根からの相対。line は 0 始まり、column は行の始まりからのバイト数。
    void jump(const std::string& path, std::size_t line, std::size_t column);
    void show_places(std::string placeholder, std::vector<analysis::Place> places);
    /// 移動する前の場所を覚え、あとで戻れるようにする。
    void remember_place();
    void travel(bool forward);

    // commands.cpp
    void open_command_palette();
    void open_encoding_palette();
    void open_line_ending_palette();
    void open_line_prompt();
    void go_to(const std::string& query, bool finish);
    void open_find(bool replacing);
    void open_pattern_palette();
    void open_project_find();
    void run_project_find();
    void open_quick_open();
    void open_location(const project::Location& location);
    void open_result();
    void step_result(bool forward);
    void apply_results();
    void step_find(bool forward);
    void change_query(const std::function<void(search::Query&)>& change);
    [[nodiscard]] ui::FindBar find_bar();
    [[nodiscard]] editor::Style typing_style() const;
    void edited();

    // input.cpp
    void on_key(const platform::KeyPress& press);
    /// 入力欄に焦点があるときのキー。使ったら true。
    bool on_field_key(const platform::KeyPress& press);
    void on_text(const std::string& text);
    void on_composition(const platform::Composition& composition);
    void on_pointer(const platform::PointerButton& event);
    void on_move(const platform::PointerMove& event);
    void on_wheel(const platform::Wheel& event);
    void drag_to(float x, float y);
    void finish_composition();

    enum class Drag : std::uint8_t { None, Text, Scrollbar, Panel };

    // 裏の仕事は受信箱とウィンドウを使うので、プールを後に置いて先に止める。
    platform::Window window_;
    base::Mailbox mailbox_;
    base::JobPool pool_;
    session::Services services_{pool_, mailbox_};
    Appearance appearance_;
    std::optional<render::Renderer> renderer_;

    std::vector<std::shared_ptr<session::FileSession>> files_; // 空にはならない
    std::size_t active_ = 0;
    int untitled_ = 0;
    session::Cursor cursor_;

    scene::Scene scene_;
    view::EditorView view_;
    ui::Panel panel_;
    ui::Palette palette_;
    Colors colors_{services_};
    Find find_{services_};
    Project project_{services_};
    Symbols symbols_{services_};
    History history_;
    std::string include_;                           // プロジェクト全体の検索の対象
    bool find_project_ = false;                     // 検索の帯がプロジェクト全体用
    std::optional<search::Pattern> result_pattern_; // 結果の一覧で強調する式
    std::string wanted_focus_;                      // 次の宣言のあとで焦点を当てる入力欄
    std::optional<ui::Notice> notice_;
    view::Preedit preedit_;
    std::vector<std::function<void()>> deferred_; // 部品の操作は、Tela の処理が終わってから行う

    Drag drag_ = Drag::None;
    float drag_x_ = 0, drag_y_ = 0;
    float grip_offset_ = 0;         // つまみの中の、つかんだ位置
    editor::Selection drag_origin_; // ダブルクリックでは最初の単語
    int drag_clicks_ = 1;

    base::Time blink_from_;
    base::Time disk_checked_;
    std::optional<base::Time> input_at_; // 次のフレームで表示に反映される、最も古い入力
    std::string title_;
    bool caret_shown_ = true;
    bool focused_ = true;
    bool checking_settings_ = false;
    bool dirty_ = true;
    bool panel_stale_ = false; // 並べたあとに入力があったか
    bool quit_ = false;
    bool replacing_ = false; // 検索の帯に、置換の欄も出す
    std::string failure_;
    bool validation_ = false;
    bool vsync_ = false;
};

} // namespace velox::app
