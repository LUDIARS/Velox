// Domain: application
// 画面のパターンとテーマ、メニュー、道具の帯。
#include "app.h"
#include "velox/base/wide.h"
#include "velox/settings/edit.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iterator>
#include <span>
#include <utility>

namespace velox::app {
namespace {

using settings::Command;
using ui::Icon;

struct Row {
    Command command;
    bool separated = false;
};
struct HeadingView {
    const char* label;
    base::Key key;
    std::span<const Row> rows;
};

constexpr std::array kFile{
    Row{Command::NewFile},         Row{Command::Open},       Row{Command::Save},
    Row{Command::SaveAs},          Row{Command::Reload},     Row{Command::Close},
    Row{Command::QuickOpen, true}, Row{Command::OpenFolder}, Row{Command::Quit, true},
};
constexpr std::array kEdit{
    Row{Command::Undo},
    Row{Command::Redo},
    Row{Command::Cut, true},
    Row{Command::Copy},
    Row{Command::Paste},
    Row{Command::SelectAll},
    Row{Command::DeleteLine, true},
    Row{Command::DuplicateLine},
    Row{Command::MoveLineUp},
    Row{Command::MoveLineDown},
    Row{Command::Indent, true},
    Row{Command::Outdent},
};
constexpr std::array kConvert{
    Row{Command::EncodingUtf8},  Row{Command::EncodingUtf8Bom},      Row{Command::EncodingShiftJis},
    Row{Command::EncodingUtf16}, Row{Command::LineEndingCrLf, true}, Row{Command::LineEndingLf},
};
constexpr std::array kSearch{
    Row{Command::Find},           Row{Command::FindNext},       Row{Command::FindPrevious},
    Row{Command::Replace},        Row{Command::SuggestPattern}, Row{Command::FindInProject, true},
    Row{Command::NextResult},     Row{Command::PreviousResult}, Row{Command::GoToLine, true},
    Row{Command::GoToDefinition}, Row{Command::FindReferences}, Row{Command::FindSymbolInFile},
    Row{Command::FindSymbol},     Row{Command::GoBack},         Row{Command::GoForward},
};
constexpr std::array kTools{
    Row{Command::ProjectOverview}, Row{Command::Preview},          Row{Command::ShowType},
    Row{Command::AiChat, true},    Row{Command::AiRewrite},        Row{Command::AiComplete},
    Row{Command::AiKey},           Row{Command::VoiceModel, true},
};
constexpr std::array kWindow{Row{Command::NextTab}, Row{Command::PreviousTab}};
constexpr std::array kHelp{Row{Command::Palette}};

// 設定の中身は、画面のパターンの表からも作る。
constexpr std::size_t kSettingsMenu = 5;
constexpr std::size_t kWindowMenu = 6;
constexpr std::array<HeadingView, 8> kHeadings{{
    {"ファイル(F)", base::Key::F, kFile},
    {"編集(E)", base::Key::E, kEdit},
    {"変換(C)", base::Key::C, kConvert},
    {"検索(S)", base::Key::S, kSearch},
    {"ツール(T)", base::Key::T, kTools},
    {"設定(O)", base::Key::O, {}},
    {"ウィンドウ(W)", base::Key::W, kWindow},
    {"ヘルプ(H)", base::Key::H, kHelp},
}};

struct ToolView {
    Icon icon;
    Command command;
    bool separated = false;
};
constexpr std::array kToolBar{
    ToolView{Icon::NewFile, Command::NewFile},
    ToolView{Icon::Open, Command::Open},
    ToolView{Icon::Save, Command::Save},
    ToolView{Icon::Undo, Command::Undo, true},
    ToolView{Icon::Redo, Command::Redo},
    ToolView{Icon::Cut, Command::Cut, true},
    ToolView{Icon::Copy, Command::Copy},
    ToolView{Icon::Paste, Command::Paste},
    ToolView{Icon::Find, Command::Find, true},
    ToolView{Icon::Previous, Command::FindPrevious},
    ToolView{Icon::Next, Command::FindNext},
    ToolView{Icon::Replace, Command::Replace},
    ToolView{Icon::FindInProject, Command::FindInProject},
    ToolView{Icon::Outline, Command::FindSymbolInFile, true},
    ToolView{Icon::Wrap, Command::ToggleWrap},
    ToolView{Icon::Look, Command::ChooseLook, true},
    ToolView{Icon::Commands, Command::Palette},
};

struct ThemeView {
    settings::Appearance appearance;
    Command command;
    std::string_view id;
};
constexpr std::array kThemes{
    ThemeView{settings::Appearance::System, Command::ThemeSystem, "system"},
    ThemeView{settings::Appearance::Light, Command::ThemeLight, "light"},
    ThemeView{settings::Appearance::Dark, Command::ThemeDark, "dark"},
};

/// 画面のパターンを選ぶ操作は、パターンと同じ順に並ぶ。
Command command_of(settings::Screen screen) noexcept {
    return static_cast<Command>(std::to_underlying(Command::ScreenStandard) +
                                std::to_underlying(screen));
}
static_assert(std::to_underlying(Command::ScreenBare) -
                  std::to_underlying(Command::ScreenStandard) + 1 ==
              settings::kScreenCount);

std::string quoted(std::string_view text) { return "\"" + std::string(text) + "\""; }

} // namespace

const settings::ScreenView& App::screen() const {
    return settings::info(appearance_.settings().screen);
}

void App::set_up_menu() {
    std::vector<ui::Menu::Heading> headings;
    for (const auto& heading : kHeadings) headings.push_back({heading.label, heading.key});
    menu_.set_headings(std::move(headings), [this](std::size_t index) { return menu_of(index); });
}

bool App::is_on(Command command) {
    const auto& settings = appearance_.settings();
    if (command == command_of(settings.screen)) return true;
    if (const auto theme = std::ranges::find(kThemes, command, &ThemeView::command);
        theme != kThemes.end())
        return settings.appearance == theme->appearance;
    auto& active = file();
    switch (command) {
        case Command::ToggleWrap: return settings.wrap;
        case Command::ToggleRuler: return screen().ruler && settings.show_ruler;
        case Command::ToggleLineNumbers: return screen().line_numbers && settings.line_numbers;
        case Command::EncodingUtf8: return active.encoding() == text::Encoding::Utf8;
        case Command::EncodingUtf8Bom: return active.encoding() == text::Encoding::Utf8Bom;
        case Command::EncodingShiftJis: return active.encoding() == text::Encoding::ShiftJis;
        case Command::EncodingUtf16: return active.encoding() == text::Encoding::Utf16Le;
        case Command::LineEndingLf: return active.line_ending() == text::LineEnding::Lf;
        case Command::LineEndingCrLf: return active.line_ending() == text::LineEnding::CrLf;
        default: return false;
    }
}

ui::MenuItem App::menu_item(Command command, bool separated) {
    const auto chord = appearance_.settings().keys.chord_for(command);
    return {.label = std::string(settings::info(command).title),
            .detail = chord ? settings::to_string(*chord) : std::string(),
            .on = is_on(command),
            .action = [this,
                       command] { deferred_.emplace_back([this, command] { execute(command); }); },
            .separated = separated};
}

std::vector<ui::MenuItem> App::look_items() {
    std::vector<ui::MenuItem> items;
    for (const auto& view : settings::screens())
        items.push_back(menu_item(command_of(view.screen)));
    for (const auto& theme : kThemes)
        items.push_back(menu_item(theme.command, &theme == &kThemes.front()));
    return items;
}

std::vector<ui::MenuItem> App::menu_of(std::size_t index) {
    std::vector<ui::MenuItem> items;
    if (index == kSettingsMenu) {
        items = look_items();
        items.push_back(menu_item(Command::ToggleLineNumbers, true));
        items.push_back(menu_item(Command::ToggleRuler));
        items.push_back(menu_item(Command::ToggleWrap));
        items.push_back(menu_item(Command::ZoomIn, true));
        items.push_back(menu_item(Command::ZoomOut));
        items.push_back(menu_item(Command::ZoomReset));
        items.push_back(menu_item(Command::OpenSettings, true));
        return items;
    }
    for (const auto& row : kHeadings[index].rows)
        items.push_back(menu_item(row.command, row.separated));
    if (index == kWindowMenu) {
        constexpr std::size_t kMost = 20;
        for (std::size_t i = 0; i < std::min(files_.size(), kMost); ++i)
            items.push_back(
                {.label = files_[i]->name(),
                 .detail = files_[i]->modified() ? "未保存" : "",
                 .on = i == active_,
                 .action = [this, i] { deferred_.emplace_back([this, i] { activate(i); }); },
                 .separated = i == 0});
    }
    return items;
}

void App::open_context_menu(float x, float y) {
    std::vector<ui::MenuItem> items{
        menu_item(Command::Cut),
        menu_item(Command::Copy),
        menu_item(Command::Paste),
        menu_item(Command::SelectAll),
        menu_item(Command::GoToDefinition, true),
        menu_item(Command::FindReferences),
    };
    auto look = look_items();
    look.front().separated = true;
    std::ranges::move(look, std::back_inserter(items));
    items.push_back(menu_item(Command::Palette, true));
    const float scale = appearance_.look().scale;
    menu_.open_at(std::move(items), x / scale, y / scale);
    dirty_ = true;
}

void App::open_menu() {
    if (screen().menu) {
        menu_.open(0);
        menu_.key(base::Key::Down);
        return;
    }
    const auto& caret = view_.caret_area();
    open_context_menu(caret.x, caret.y + caret.height);
    menu_.key(base::Key::Down);
}

std::vector<ui::Tool> App::tools() {
    std::vector<ui::Tool> tools;
    if (!screen().tools) return tools;
    for (std::size_t i = 0; i < kToolBar.size(); ++i) {
        const auto& view = kToolBar[i];
        tools.push_back({.icon = view.icon,
                         .separated = view.separated,
                         .on = is_on(view.command),
                         .hot = hot_tool_ == i,
                         .action = [this, command = view.command] {
                             deferred_.emplace_back([this, command] { execute(command); });
                         }});
    }
    return tools;
}

std::string App::hot_tool_text() const {
    if (!hot_tool_) return {};
    const auto command = kToolBar[*hot_tool_].command;
    const auto chord = appearance_.settings().keys.chord_for(command);
    return std::string(settings::info(command).title) +
           (chord ? " (" + settings::to_string(*chord) + ")" : "");
}

void App::point_at_tool(float x, float y) {
    if (!screen().tools) return;
    std::optional<std::size_t> hot;
    for (std::size_t i = 0; i < kToolBar.size() && !hot; ++i) {
        const auto box = panel_.bounds("tool." + std::to_string(i));
        if (x >= box.x && y >= box.y && x < box.x + box.width && y < box.y + box.height) hot = i;
    }
    if (std::exchange(hot_tool_, hot) != hot) dirty_ = true;
}

void App::choose_screen(settings::Screen chosen) {
    const auto before = appearance_.settings().screen;
    if (chosen == before) return;
    appearance_.settings().screen = chosen;
    hot_tool_.reset();
    remember_setting("window", "screen", quoted(settings::info(chosen).id));
    if (chosen != settings::Screen::Bare || notice_) return;
    // 何も出さない画面から戻る道を、最初に 1 度見せる。文字を打つと消える。
    const auto menu = appearance_.settings().keys.chord_for(Command::Menu);
    show_notice(ui::Tone::Neutral,
                "右クリック" + (menu ? "か " + settings::to_string(*menu) : std::string()) +
                    " で、画面やテーマを選び直せます",
                {answer("元の画面に戻す", [this, before] { choose_screen(before); }),
                 answer("閉じる", [] {})});
    notice_brief_ = true;
}

void App::choose_theme(settings::Appearance chosen) {
    appearance_.settings().appearance = chosen;
    window_.set_dark_frame(appearance_.dark());
    remember_setting("theme", "mode",
                     quoted(std::ranges::find(kThemes, chosen, &ThemeView::appearance)->id));
}

void App::open_look_palette() {
    std::vector<Command> commands;
    ui::Palette::Request request{
        .placeholder = "画面とテーマ", .choices = {}, .done = {}, .changed = {}};
    for (const auto& view : settings::screens()) commands.push_back(command_of(view.screen));
    for (const auto& theme : kThemes) commands.push_back(theme.command);
    for (const auto command : commands)
        request.choices.push_back({std::string(settings::info(command).title),
                                   is_on(command) ? "使用中" : "",
                                   std::string(settings::info(command).id)});
    request.done = [this, commands](std::optional<std::size_t> choice, const std::string&) {
        if (choice)
            deferred_.emplace_back([this, command = commands[*choice]] { execute(command); });
    };
    palette_.open(std::move(request));
}

void App::remember_setting(std::string_view table, std::string_view key, std::string_view value) {
    const auto& path = appearance_.file();
    const auto fail = [this](std::string_view reason) {
        show_notice(ui::Tone::Warning,
                    "切り替えましたが、次の起動までは残りません: " + std::string(reason));
    };
    std::error_code error;
    std::string source(settings::default_file());
    if (std::filesystem::exists(path, error)) {
        constexpr std::size_t kMost = std::size_t{4} << 20;
        auto read = text::read_file(path, kMost);
        if (!read) return fail(text::to_string(read.error()));
        source = std::move(*read);
    } else {
        std::filesystem::create_directories(path.parent_path(), error);
    }
    const auto edited = settings::set_value(source, table, key, value);
    if (!edited) return fail(settings::to_string(edited.error()));
    if (const auto written = text::write_file(path, *edited); !written)
        return fail(text::to_string(written.error()));
    // 自分で書いた分は、外での書き換えとして読み直さない。
    appearance_.set_stamp(session::stamp_of(path));
}

} // namespace velox::app
