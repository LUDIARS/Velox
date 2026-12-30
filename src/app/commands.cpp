// Domain: application
// 操作の実行と、操作を選ぶ窓。
#include "velox/editor/commands.h"

#include "app.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <utility>

namespace velox::app {

using settings::Command;

editor::Style App::typing_style() const {
    const auto& active = *files_[active_];
    const auto& language = appearance_.language(active);
    return {.tab_width = language.tab_width,
            .insert_spaces = language.insert_spaces,
            .line_break = std::string(active.line_break())};
}

void App::edited() {
    auto& active = file();
    cursor_.forget_column();
    active.viewport().reveal(active.document().text(), active.document().selection().head);
    blink_from_ = base::Clock::now();
    caret_shown_ = true;
    if (std::exchange(notice_brief_, false)) notice_.reset();
    dirty_ = true;
}

void App::execute(Command command) {
    finish_composition();
    dirty_ = true;
    auto& active = file();
    auto& document = active.document();
    const auto style = typing_style();
    const auto edit = [&](auto&& change) {
        if (!active.complete()) return;
        change();
        edited();
    };
    auto& settings = appearance_.settings();
    // 本文の中に出すものは、画面のパターンが出さないと決めていれば出ない。
    const auto toggle = [&](bool shows, bool& value, std::string_view key) {
        if (!shows) {
            show_notice(ui::Tone::Neutral,
                        "この画面では出しません。画面のパターンを替えてください");
            return;
        }
        value = !value;
        remember_setting("editor", key, value ? "true" : "false");
    };
    switch (command) {
        case Command::NewFile: add(session::FileSession::untitled(services_, ++untitled_)); break;
        case Command::Open:
            if (const auto path = window_.ask_open()) open(*path);
            break;
        case Command::Save: save_active(false); break;
        case Command::SaveAs: save_active(true); break;
        case Command::Close: request_close(active_); break;
        case Command::Reload:
            if (active.path().empty()) break;
            if (active.modified())
                disk_changed(files_[active_], session::FileSession::Disk::Changed);
            else
                static_cast<void>(active.reload());
            break;
        case Command::Quit: request_quit(); break;
        case Command::NextTab: activate((active_ + 1) % files_.size()); break;
        case Command::PreviousTab: activate((active_ + files_.size() - 1) % files_.size()); break;
        case Command::Undo: edit([&] { document.undo(); }); break;
        case Command::Redo: edit([&] { document.redo(); }); break;
        case Command::Cut:
        case Command::Copy: {
            const auto clip = editor::copy(document);
            if (!clip.text.empty()) window_.set_clipboard(clip.text);
            if (command == Command::Cut) edit([&] { editor::cut(document); });
            break;
        }
        case Command::Paste: {
            const std::string text = window_.clipboard();
            if (!text.empty()) edit([&] { editor::paste(document, text, style); });
            break;
        }
        case Command::SelectAll: document.select({0, document.text().size()}); break;
        case Command::DeleteLine: edit([&] { editor::delete_lines(document); }); break;
        case Command::DuplicateLine: edit([&] { editor::duplicate_lines(document, style); }); break;
        case Command::MoveLineUp: edit([&] { editor::move_lines(document, false, style); }); break;
        case Command::MoveLineDown: edit([&] { editor::move_lines(document, true, style); }); break;
        case Command::Indent: edit([&] { editor::indent(document, style); }); break;
        case Command::Outdent: edit([&] { editor::outdent(document, style); }); break;
        case Command::Find: open_find(false); break;
        case Command::Replace: open_find(true); break;
        case Command::FindNext: step_find(true); break;
        case Command::FindPrevious: step_find(false); break;
        case Command::FindCase:
            change_query([](search::Query& query) { query.match_case = !query.match_case; });
            break;
        case Command::FindWord:
            change_query([](search::Query& query) { query.whole_word = !query.whole_word; });
            break;
        case Command::FindRegex:
            change_query([](search::Query& query) { query.regex = !query.regex; });
            break;
        case Command::SuggestPattern: open_pattern_palette(); break;
        case Command::OpenFolder:
            if (const auto folder = window_.ask_open_folder()) project_.open(*folder);
            break;
        case Command::QuickOpen: open_quick_open(); break;
        case Command::FindInProject: open_project_find(); break;
        case Command::OpenResult: open_result(); break;
        case Command::NextResult: step_result(true); break;
        case Command::PreviousResult: step_result(false); break;
        case Command::GoToLine: open_line_prompt(); break;
        case Command::GoToDefinition: go_to_definition(); break;
        case Command::FindReferences: find_references(); break;
        case Command::ShowType: show_type(); break;
        case Command::FindSymbol: open_symbol_palette(); break;
        case Command::FindSymbolInFile: open_outline_palette(); break;
        case Command::GoBack: travel(false); break;
        case Command::GoForward: travel(true); break;
        case Command::ProjectOverview: open_overview(); break;
        case Command::Preview: toggle_preview(); break;
        case Command::AiChat: open_chat(); break;
        case Command::AiRewrite: rewrite_selection(); break;
        case Command::AiPatterns: suggest_patterns(); break;
        case Command::AiExplainPattern: explain_pattern(); break;
        case Command::AiComplete: request_completion(true); break;
        case Command::AiCompletion:
            assistant_.set_completion(!assistant_.completion());
            show_notice(ui::Tone::Neutral, assistant_.completion()
                                               ? "入力が止まると、続きの候補を出します"
                                               : "入力中の候補は出しません");
            break;
        case Command::AiAdopt: adopt_review(false); break;
        case Command::AiAdoptAll: adopt_review(true); break;
        case Command::AiStop:
            assistant_.stop_chat();
            assistant_.cancel(Assistant::Use::Work);
            break;
        case Command::AiNewChat:
            assistant_.new_chat();
            side_.clear();
            break;
        case Command::AiKey: ask_key({}); break;
        case Command::AiForgetKey:
            assistant_.forget_key();
            show_notice(ui::Tone::Good, "保存していた鍵を消しました");
            break;
        case Command::AiProject: {
            const auto& root = project_.root();
            if (root.empty()) {
                show_notice(ui::Tone::Neutral, "フォルダーを開いてから使ってください");
                break;
            }
            const bool allow = !assistant_.allowed(root);
            assistant_.allow(root, allow);
            if (!allow) assistant_.stop_chat();
            show_notice(ui::Tone::Good, allow ? "このプロジェクトを AI に送れるようにしました"
                                              : "このプロジェクトは AI に送りません");
            break;
        }
        case Command::VoiceTalk:
        case Command::VoiceOrder:
            // キー以外から選んだときは、もう一度選ぶか Esc を押すまで聞く。
            if (voice_.recording())
                voice_.stop();
            else
                start_voice(command == Command::VoiceTalk ? Voice::Mode::Dictate
                                                          : Voice::Mode::Command);
            break;
        case Command::VoiceModel: choose_voice_model(); break;
        case Command::Palette: open_command_palette(); break;
        case Command::OpenSettings: {
            std::error_code error;
            const auto& path = appearance_.file();
            if (!std::filesystem::exists(path, error)) {
                std::filesystem::create_directories(path.parent_path(), error);
                if (const auto written = text::write_file(path, settings::default_file());
                    !written) {
                    show_notice(ui::Tone::Bad, "設定ファイルを作れません: " +
                                                   std::string(text::to_string(written.error())));
                    break;
                }
            }
            open(path);
            break;
        }
        case Command::ZoomIn: appearance_.zoom(1); break;
        case Command::ZoomOut: appearance_.zoom(-1); break;
        case Command::ZoomReset: appearance_.zoom(0); break;
        case Command::ThemeSystem: choose_theme(settings::Appearance::System); break;
        case Command::ThemeLight: choose_theme(settings::Appearance::Light); break;
        case Command::ThemeDark: choose_theme(settings::Appearance::Dark); break;
        case Command::ScreenStandard: choose_screen(settings::Screen::Standard); break;
        case Command::ScreenClassic: choose_screen(settings::Screen::Classic); break;
        case Command::ScreenBare: choose_screen(settings::Screen::Bare); break;
        case Command::ChooseLook: open_look_palette(); break;
        case Command::Menu: open_menu(); break;
        case Command::ToggleWrap: settings.wrap = !settings.wrap; break;
        case Command::ToggleRuler: toggle(screen().ruler, settings.show_ruler, "show_ruler"); break;
        case Command::ToggleLineNumbers:
            toggle(screen().line_numbers, settings.line_numbers, "line_numbers");
            break;
        case Command::EncodingUtf8: active.set_encoding(text::Encoding::Utf8); break;
        case Command::EncodingUtf8Bom: active.set_encoding(text::Encoding::Utf8Bom); break;
        case Command::EncodingShiftJis: active.set_encoding(text::Encoding::ShiftJis); break;
        case Command::EncodingUtf16: active.set_encoding(text::Encoding::Utf16Le); break;
        case Command::LineEndingLf: active.set_line_ending(text::LineEnding::Lf); break;
        case Command::LineEndingCrLf: active.set_line_ending(text::LineEnding::CrLf); break;
    }
}

void App::open_command_palette() {
    ui::Palette::Request request{
        .placeholder = "操作の名前", .choices = {}, .done = {}, .changed = {}};
    for (const auto& command : settings::commands()) {
        if (command.command == Command::Palette) continue;
        const auto chord = appearance_.settings().keys.chord_for(command.command);
        request.choices.push_back({std::string(command.title),
                                   chord ? settings::to_string(*chord) : std::string(),
                                   std::string(command.id)});
    }
    request.done = [this](std::optional<std::size_t> choice, const std::string&) {
        if (!choice) return;
        // 一覧から Palette 自身を除いた並びでの番号を、操作に戻す。
        std::size_t index = *choice;
        for (const auto& command : settings::commands()) {
            if (command.command == Command::Palette) continue;
            if (index-- == 0) {
                deferred_.emplace_back([this, chosen = command.command] { execute(chosen); });
                return;
            }
        }
    };
    palette_.open(std::move(request));
}

void App::open_encoding_palette() {
    constexpr std::array kChoices{Command::EncodingUtf8, Command::EncodingUtf8Bom,
                                  Command::EncodingShiftJis, Command::EncodingUtf16};
    ui::Palette::Request request{
        .placeholder = "保存するときの文字コード", .choices = {}, .done = {}, .changed = {}};
    for (const auto command : kChoices)
        request.choices.push_back({std::string(settings::info(command).title),
                                   {},
                                   std::string(settings::info(command).id)});
    request.done = [this, kChoices](std::optional<std::size_t> choice, const std::string&) {
        if (choice)
            deferred_.emplace_back([this, command = kChoices[*choice]] { execute(command); });
    };
    palette_.open(std::move(request));
    dirty_ = true;
}

void App::open_line_ending_palette() {
    constexpr std::array kChoices{Command::LineEndingLf, Command::LineEndingCrLf};
    ui::Palette::Request request{
        .placeholder = "改行の種類", .choices = {}, .done = {}, .changed = {}};
    for (const auto command : kChoices)
        request.choices.push_back({std::string(settings::info(command).title),
                                   {},
                                   std::string(settings::info(command).id)});
    request.done = [this, kChoices](std::optional<std::size_t> choice, const std::string&) {
        if (choice)
            deferred_.emplace_back([this, command = kChoices[*choice]] { execute(command); });
    };
    palette_.open(std::move(request));
    dirty_ = true;
}

void App::open_find(bool replacing) {
    const auto& document = file().document();
    const auto selection = document.selection();
    // 1 行の中を選んでいれば、それを探す文字にする。
    if (!selection.empty() && selection.end() - selection.begin() <= 1000) {
        std::string text = document.text().slice(selection.begin(), selection.end());
        if (!text.contains('\n'))
            change_query([&](search::Query& query) {
                query.text = std::move(text);
                query.regex = false;
            });
    }
    find_.open();
    replacing_ = replacing;
    find_project_ = false;
    wanted_focus_ = ui::FindBar::kQuery;
    dirty_ = true;
}

void App::change_query(const std::function<void(search::Query&)>& change) {
    auto query = find_.query();
    change(query);
    find_.set_query(std::move(query));
    dirty_ = true;
}

void App::step_find(bool forward) {
    if (find_project_) {
        run_project_find();
        return;
    }
    if (!find_.is_open() || find_.query().text.empty()) {
        open_find(replacing_);
        if (find_.query().text.empty()) return;
    }
    find_.remember();
    find_.refresh(files_[active_]);
    find_.step(file(), forward);
    cursor_.forget_column();
    dirty_ = true;
}

void App::open_pattern_palette() {
    struct Template {
        const char* pattern;
        const char* title;
    };
    static constexpr std::array kTemplates{
        Template{R"(^[\w:<>&*,\s~]+?\b(\w+)\s*\([^;]*$)", "関数の定義 (C++)"},
        Template{R"(\b(class|struct|enum|union)\s+\w+)", "型の定義"},
        Template{R"(^\s*#\s*include\s*[<"][^>"]+[>"])", "インクルード"},
        Template{R"(\b(TODO|FIXME|HACK|XXX)\b.*)", "TODO と FIXME"},
        Template{R"("([^"\\]|\\.)*")", "文字列"},
        Template{R"(//.*$)", "行のコメント"},
        Template{R"(\b0[xX][0-9a-fA-F]+\b|\b\d+(\.\d+)?\b)", "数値"},
        Template{R"(#[0-9a-fA-F]{6}\b)", "色の番号"},
        Template{R"(https?://[^\s"'<>)]+)", "URL"},
        Template{R"(\d{4}[-/]\d{1,2}[-/]\d{1,2})", "日付"},
        Template{R"([ \t]+$)", "行末の空白"},
        Template{R"([ぁ-んァ-ヶ一-龠々ー]+)", "日本語"},
    };
    ui::Palette::Request request{
        .placeholder = "正規表現の候補", .choices = {}, .done = {}, .changed = {}};
    std::vector<search::Query> queries;
    for (const auto& query : find_.history()) {
        request.choices.push_back({query.text, query.regex ? "履歴 (正規表現)" : "履歴", {}});
        queries.push_back(query);
    }
    for (const auto& known : kTemplates) {
        request.choices.push_back({known.title, known.pattern, known.pattern});
        queries.push_back({.text = known.pattern, .regex = true});
    }
    request.done = [this, queries = std::move(queries)](std::optional<std::size_t> choice,
                                                        const std::string&) {
        if (!choice) return;
        find_.set_query(queries[*choice]);
        find_.open();
        wanted_focus_ = ui::FindBar::kQuery;
        dirty_ = true;
    };
    palette_.open(std::move(request));
    dirty_ = true;
}

void App::open_line_prompt() {
    palette_.open({.placeholder = "行番号、または 行:桁",
                   .choices = {},
                   .done = [this](std::optional<std::size_t>,
                                  const std::string& query) { go_to(query, true); },
                   .changed = [this](const std::string& query) { go_to(query, false); }});
    remember_place();
    dirty_ = true;
}

void App::go_to(const std::string& query, bool finish) {
    std::size_t line = 0;
    std::size_t column = 1;
    const char* const last = query.data() + query.size();
    const auto [next, error] = std::from_chars(query.data(), last, line);
    if (error != std::errc{} || line == 0) return;
    if (next != last && (*next == ':' || *next == ',')) std::from_chars(next + 1, last, column);
    auto& active = file();
    const auto& text = active.document().text();
    if (!text.counted()) {
        // 数え終わるのは数 ms 後なので、結果が届いてからもう一度行う。
        if (finish)
            pool_.submit(base::Priority::Low,
                         [this, query] { mailbox_.post([this, query] { go_to(query, true); }); });
        return;
    }
    const std::size_t start = text.line_start(std::min(line, text.line_count()) - 1);
    const layout::Options wide{
        .columns = 1 << 20, .tab_width = active.viewport().options().tab_width, .wrap = false};
    const std::size_t target =
        layout::offset_at(text, layout::row_at(text, start, wide),
                          static_cast<double>(std::max<std::size_t>(column, 1) - 1), wide);
    active.viewport().center(text, target);
    dirty_ = true;
    if (!finish) return;
    active.document().select(editor::Selection::caret(target));
    edited();
}

} // namespace velox::app
