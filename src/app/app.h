// Domain: application
// アプリ全体。ウィンドウの出来事を操作に直し、変わったときだけ 1 フレーム描く。
#pragma once
#include "appearance.h"
#include "assistant.h"
#include "colors.h"
#include "find.h"
#include "options.h"
#include "preview.h"
#include "project.h"
#include "review.h"
#include "servers.h"
#include "side.h"
#include "symbols.h"
#include "velox/base/jobs.h"
#include "velox/platform/instance.h"
#include "velox/platform/window.h"
#include "velox/render/renderer.h"
#include "velox/session/cursor.h"
#include "velox/session/file_session.h"
#include "velox/settings/command.h"
#include "velox/ui/chrome.h"
#include "velox/ui/find_bar.h"
#include "velox/ui/menu.h"
#include "velox/ui/palette.h"
#include "velox/ui/panel.h"
#include "velox/ui/side_bar.h"
#include "velox/view/editor_view.h"
#include "voice.h"

#include <chrono>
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

    /// 後から起動した Velox が渡すファイルを開くようにする。
    void serve(std::unique_ptr<platform::RequestListener> requests);

    // 計測のための口。
    void show() { window_.show(); }
    [[nodiscard]] std::expected<render::FrameReport, std::string> draw();
    void step(bool wait);
    /// GPU で描けるようになるまで待つ。
    [[nodiscard]] std::expected<void, std::string> wait_for_gpu();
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

    // look.cpp
    [[nodiscard]] const settings::ScreenView& screen() const;
    void set_up_menu();
    /// 今それになっている操作か。メニューの印に使う。
    [[nodiscard]] bool is_on(settings::Command command);
    [[nodiscard]] ui::MenuItem menu_item(settings::Command command, bool separated = false);
    [[nodiscard]] std::vector<ui::MenuItem> look_items();
    [[nodiscard]] std::vector<ui::MenuItem> menu_of(std::size_t index);
    /// (x, y) は物理ピクセル。
    void open_context_menu(float x, float y);
    void open_menu();
    [[nodiscard]] std::vector<ui::Tool> tools();
    [[nodiscard]] std::string hot_tool_text() const;
    void point_at_tool(float x, float y);
    void choose_screen(settings::Screen chosen);
    void choose_theme(settings::Appearance chosen);
    void open_look_palette();
    /// 選んだことを設定ファイルに書き足し、次の起動でも使う。
    void remember_setting(std::string_view table, std::string_view key, std::string_view value);

    void declare(const ui::Extent& extent, ui::Margins& margins, ui::Margins& side_margins);
    [[nodiscard]] static float side_width(float window);
    void draw_side(const view::Style& style, const ui::Margins& margins, float width, float height,
                   float scale);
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
    /// 自前の索引から、head にある name の定義へ移る。
    void define_from_index(const std::string& name, std::size_t head);
    void find_references();
    void show_type();
    /// 言語サーバーが使えるなら聞き、返ってきたときに本文と見ているファイルが同じなら answered
    /// を呼ぶ。 答えが無かったときは空の答えを渡す。使えなければ何もせず false。
    bool ask_server(lsp::Question question, std::size_t at,
                    std::function<void(const lsp::Answer&)> answered);
    void show_answers(const std::string& name, const std::vector<lsp::Place>& places);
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
    /// 検索の結果を書く一覧。前のものが開いていれば、それを使う。
    [[nodiscard]] std::shared_ptr<session::FileSession> results_page();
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

    // ai_commands.cpp
    /// AI を使えるか。使えなければ、鍵や許しを求め、済んだら then をする。
    bool ai_ready(std::function<void()> then);
    void ask_key(std::function<void()> then);
    [[nodiscard]] ai::Workspace workspace() const;
    /// 選択か検索の結果を、次の頼みと一緒に渡すものにする。
    void attach_selection();
    void attach_results();
    void open_chat();
    void send_chat();
    [[nodiscard]] ui::SideBar side_bar();
    void show_review(std::string title, std::vector<Proposal> proposals);
    [[nodiscard]] std::shared_ptr<session::FileSession> open_for_review(const Proposal& proposal);
    void adopt_review(bool all);
    void step_review(bool forward);
    [[nodiscard]] ai::Selected around(std::size_t begin, std::size_t end, std::size_t reach) const;
    void rewrite_selection();
    void suggest_patterns();
    void try_patterns(const std::vector<ai::PatternIdea>& ideas);
    void explain_pattern();
    /// カーソルの所の続きを頼む。asked は、利用者が操作で求めたとき。
    void request_completion(bool asked);
    /// 出している候補が、今の本文とカーソルのものか。
    [[nodiscard]] bool ghost_fresh() const;
    bool accept_ghost();
    void update_completion(base::Time now);

    // voice_commands.cpp
    void on_voice_key(Voice::Mode mode, const platform::KeyPress& press);
    void on_voice_release(platform::Key key);
    bool start_voice(Voice::Mode mode);
    void choose_voice_model();
    /// カーソルの所で、話した記号の言葉をコードに直すか。
    [[nodiscard]] bool dictating_code();
    /// 話した言葉を、カーソルの所に入れる形にする。
    [[nodiscard]] std::string spoken_text(const std::string& said);
    void on_phrase(const std::string& said);
    void run_order(const voice::Order& order);

    // input.cpp
    /// 会話の文字を選んでいるときのキー。使ったら true。
    bool on_side_key(const platform::KeyPress& press);
    bool on_side_pointer(const platform::PointerButton& event);
    void on_key(const platform::KeyPress& press);
    /// 入力欄に焦点があるときのキー。使ったら true。
    bool on_field_key(const platform::KeyPress& press);
    void on_text(const std::string& text);
    void on_composition(const platform::Composition& composition);
    void on_pointer(const platform::PointerButton& event);
    void on_context(const platform::PointerButton& event);
    void on_move(const platform::PointerMove& event);
    void on_wheel(const platform::Wheel& event);
    void drag_to(float x, float y);
    void finish_composition();

    enum class Drag : std::uint8_t { None, Text, Scrollbar, Panel, Side };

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
    Servers servers_{services_}; // スレッドが受信箱を使うので、受信箱より後に置く
    History history_;
    Preview preview_;
    float preview_left_ = 0; // プレビューの左端 (物理ピクセル)
    void toggle_preview();
    void open_link(const std::string& target);
    Review review_{services_};
    Side side_{services_};
    float side_left_ = 0; // 会話の欄の左端 (物理ピクセル)。開いていなければウィンドウの右端
    Assistant assistant_; // スレッドがプールと受信箱を使うので、どちらよりも後に置く
    Voice voice_;
    platform::Key voice_key_ = platform::Key::None; // 押している間だけ聞くためのキー
    base::Time voice_pressed_;

    struct GhostText {
        std::weak_ptr<session::FileSession> file;
        std::uint64_t version = 0;
        std::size_t at = 0;
        std::string text; // まだ届いていなければ空
    };
    struct Edited {
        std::weak_ptr<session::FileSession> file;
        std::uint64_t version = 0;
    };
    static constexpr std::chrono::milliseconds kCompletionDelay{150};
    GhostText ghost_;
    Edited completion_seen_;
    std::optional<base::Time> completion_due_;      // 自動の候補を頼む時刻
    std::string include_;                           // プロジェクト全体の検索の対象
    bool find_project_ = false;                     // 検索の帯がプロジェクト全体用
    std::optional<search::Pattern> result_pattern_; // 結果の一覧で強調する式
    std::string wanted_focus_; // 次の宣言のあとで焦点を当てる入力欄
    std::optional<ui::Notice> notice_;
    bool notice_brief_ = false; // 文字を打ったら消す知らせ
    ui::Menu menu_;
    std::optional<std::size_t> hot_tool_; // マウスが上にある、道具の帯のボタン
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
    std::unique_ptr<platform::RequestListener> requests_; // 受信箱に送るので、最初に止める
};

} // namespace velox::app
