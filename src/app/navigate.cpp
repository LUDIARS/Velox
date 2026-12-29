// Domain: application
// 定義や使っている所への移動と、プロジェクトの概要。
#include "app.h"
#include "velox/analysis/overview.h"
#include "velox/base/unicode.h"
#include "velox/base/wide.h"
#include "velox/editor/motion.h"

#include <algorithm>
#include <map>
#include <sstream>
#include <utility>

namespace velox::app {
namespace {

ui::Palette::Choice choice_of(const analysis::Place& place) {
    const auto& symbol = place.get();
    std::string title(place.scope());
    if (!title.empty()) title += "::";
    title += place.name();
    std::string detail = std::string(syntax::to_string(symbol.kind)) + "  " + place.file->path +
                         ":" + std::to_string(symbol.line + 1);
    if (!symbol.definition) detail = "宣言  " + detail;
    return {std::move(title), std::move(detail), {}};
}

/// at にある名前の、前に付いた外側の名前 (Foo::bar の Foo)。無ければ空。
std::string written_scope(const text::Text& text, std::size_t begin) {
    if (begin < 3 || text.slice(begin - 2, begin) != "::") return {};
    const auto outer = editor::word_at(text, begin - 3);
    return outer.end() == begin - 2 ? text.slice(outer.begin(), outer.end()) : std::string();
}

bool is_name(std::string_view text) noexcept {
    return !text.empty() && text.size() < 200 && !(text[0] >= '0' && text[0] <= '9') &&
           std::ranges::all_of(text, [](char c) {
               return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                      (c >= 'A' && c <= 'Z') || static_cast<unsigned char>(c) >= 0x80;
           });
}

/// head にある名前。カーソルが名前のすぐ後ろにあるときも、その名前とする。無ければ空。
editor::Selection name_at(const text::Text& text, std::size_t head) {
    const auto here = editor::word_at(text, head);
    if (is_name(text.slice(here.begin(), here.end()))) return here;
    const auto before = editor::word_at(text, head > 0 ? head - 1 : 0);
    if (before.end() == head && is_name(text.slice(before.begin(), before.end()))) return before;
    return editor::Selection::caret(head);
}

constexpr std::size_t kMostShown = 500; // 使っている所の一覧に出す行の長さ

} // namespace

void App::remember_place() {
    const auto& active = files_[active_];
    history_.push({active, active->path(), active->document().selection().head});
}

void App::travel(bool forward) {
    const auto& active = files_[active_];
    const auto spot =
        history_.move(forward, {active, active->path(), active->document().selection().head});
    if (!spot) return;
    const auto found = std::ranges::find(files_, spot->file.lock());
    if (found != files_.end())
        activate(static_cast<std::size_t>(found - files_.begin()));
    else if (spot->path.empty() || !open(spot->path))
        return;
    auto& document = file().document();
    document.select(editor::Selection::caret(std::min(spot->at, document.text().size())));
    file().viewport().center(document.text(), document.selection().head);
    edited();
}

void App::jump(const std::string& path, std::size_t line, std::size_t column) {
    if (!open(project_.root() / base::path_from_utf8(path))) return;
    const auto go = [this, line, column](const auto& self) -> void {
        auto& document = file().document();
        const auto& text = document.text();
        if (!text.counted()) {
            pool_.submit(base::Priority::Low,
                         [this, self] { mailbox_.post([self] { self(self); }); });
            return;
        }
        const std::size_t start = text.line_start(std::min(line, text.line_count() - 1));
        const std::size_t at = std::min(start + column, text.line_end(start));
        document.select(editor::Selection::caret(at));
        file().viewport().center(text, at);
        edited();
    };
    go(go);
}

void App::show_places(std::string placeholder, std::vector<analysis::Place> places) {
    ui::Palette::Request request{
        .placeholder = std::move(placeholder), .choices = {}, .done = {}, .changed = {}};
    for (const auto& place : places) request.choices.push_back(choice_of(place));
    request.done = [this, places = std::move(places)](std::optional<std::size_t> choice,
                                                      const std::string&) {
        if (!choice) return;
        deferred_.emplace_back([this, place = places[*choice]] {
            remember_place();
            jump(place.file->path, place.get().line, place.get().column);
        });
    };
    palette_.open(std::move(request));
    dirty_ = true;
}

void App::go_to_definition() {
    const auto& document = file().document();
    const auto& text = document.text();
    const std::size_t head = document.selection().head;
    // #include の行なら、そのファイルを開く。
    if (project_.files()) {
        const std::size_t start = text.line_begin(head);
        const std::string line = text.slice(start, std::min(text.line_end(head), start + 500));
        const std::size_t mark = line.find_first_not_of(" \t");
        if (mark != std::string::npos && line[mark] == '#' && line.contains("include")) {
            const std::size_t open = line.find_first_of("\"<");
            const std::size_t close =
                open == std::string::npos ? open : line.find_first_of("\">", open + 1);
            if (close != std::string::npos) {
                const std::string target = line.substr(open + 1, close - open - 1);
                const auto here = project_.relative(file().path());
                if (const auto path = analysis::resolve_include(*project_.files(), target, here)) {
                    remember_place();
                    jump(*path, 0, 0);
                    return;
                }
            }
        }
    }
    const auto word = name_at(text, head);
    const std::string name = text.slice(word.begin(), word.end());
    if (name.empty()) return;
    if (ask_server(lsp::Question::Definition, word.begin(),
                   [this, name, head](const lsp::Answer& answer) {
                       if (answer.places.empty())
                           define_from_index(name, head);
                       else
                           show_answers(name, answer.places);
                   }))
        return;
    define_from_index(name, head);
}

bool App::ask_server(lsp::Question question, std::size_t at,
                     std::function<void(const lsp::Answer&)> answered) {
    const auto& language = appearance_.language(file());
    if (!servers_.ready(file(), language)) return false;
    servers_.ask(
        question, file(), language, at,
        [this, answered = std::move(answered), weak = std::weak_ptr(files_[active_]),
         text = file().document().text()](const auto& answer) {
            // 待っている間に、別のファイルに移ったか書き足したら、もう出さない。
            if (weak.lock() != files_[active_] || !file().document().text().same_version(text))
                return;
            answered(answer.value_or(lsp::Answer{}));
            dirty_ = true;
        });
    return true;
}

void App::show_answers(const std::string& name, const std::vector<lsp::Place>& places) {
    const auto path_of = [this](const lsp::Place& place) {
        std::string path = project_.relative(place.path);
        return path.empty() ? base::path_to_utf8(place.path) : path; // 外のヘッダーは絶対パス
    };
    if (places.size() == 1) {
        remember_place();
        jump(path_of(places[0]), places[0].line, places[0].column);
        return;
    }
    ui::Palette::Request request{
        .placeholder = name + " の定義", .choices = {}, .done = {}, .changed = {}};
    for (const auto& place : places) {
        const std::size_t start = std::min(place.text.find_first_not_of(" \t"), place.text.size());
        request.choices.push_back(
            {place.text.substr(start), path_of(place) + ":" + std::to_string(place.line + 1), {}});
    }
    request.done = [this, places, path_of](std::optional<std::size_t> choice, const std::string&) {
        if (!choice) return;
        deferred_.emplace_back([this, place = places[*choice], path = path_of(places[*choice])] {
            remember_place();
            jump(path, place.line, place.column);
        });
    };
    palette_.open(std::move(request));
}

void App::show_type() {
    const auto& document = file().document();
    const std::size_t at = name_at(document.text(), document.selection().head).begin();
    const bool asked = ask_server(lsp::Question::Hover, at, [this](const lsp::Answer& answer) {
        ui::Palette::Request request{.placeholder = "型と説明 (選ぶと、その行を写します)",
                                     .choices = {},
                                     .done = {},
                                     .changed = {}};
        std::istringstream lines(answer.hover);
        for (std::string line; std::getline(lines, line);)
            if (line.find_first_not_of(" \t\r") != std::string::npos && !line.starts_with("```"))
                request.choices.push_back({line, {}, {}});
        if (request.choices.empty()) {
            show_notice(ui::Tone::Neutral, "ここには、出せる説明がありません");
            return;
        }
        request.done = [this, choices = request.choices](std::optional<std::size_t> choice,
                                                         const std::string&) {
            if (choice) window_.set_clipboard(choices[*choice].title);
        };
        palette_.open(std::move(request));
    });
    if (!asked)
        show_notice(ui::Tone::Neutral,
                    "型を見るには、言語サーバーが要ります。設定の server を見てください");
}

void App::define_from_index(const std::string& name, std::size_t head) {
    const auto& text = file().document().text();
    const auto word = name_at(text, head);
    if (!symbols_.index()) {
        show_notice(ui::Tone::Neutral, symbols_.building()
                                           ? "索引を作っています。少し待ってください"
                                           : "フォルダーを開くと、定義へ移動できます");
        return;
    }
    auto places = analysis::find(*symbols_.index(), name);
    // Foo::bar と書いてあれば、Foo の中のものに絞る。
    if (const std::string outer = written_scope(text, word.begin()); !outer.empty()) {
        auto inside = places;
        std::erase_if(inside, [&](const analysis::Place& place) {
            const auto scope = place.scope();
            return !(scope == outer || scope.ends_with("::" + outer));
        });
        if (!inside.empty()) places = std::move(inside);
    }
    const bool defined = std::ranges::any_of(
        places, [](const analysis::Place& place) { return place.get().definition; });
    // 中身のある定義があれば、宣言は出さない。
    if (defined)
        std::erase_if(places, [](const analysis::Place& place) { return !place.get().definition; });
    if (places.empty()) {
        show_notice(ui::Tone::Neutral, name + " の定義は、このプロジェクトに見つかりません");
        return;
    }
    if (places.size() == 1) {
        remember_place();
        jump(places[0].file->path, places[0].get().line, places[0].get().column);
        return;
    }
    show_places(name + " の定義", std::move(places));
}

void App::find_references() {
    const auto& document = file().document();
    const auto selection = document.selection();
    const auto word = selection.empty() ? name_at(document.text(), selection.head) : selection;
    const std::string name = document.text().slice(word.begin(), word.end());
    if (!is_name(name)) return;
    if (project_.root().empty()) project_.adopt(file().path());
    const auto by_name = [this, name] {
        find_.set_query({.text = name, .regex = false, .match_case = true, .whole_word = true});
        include_.clear();
        remember_place();
        run_project_find();
    };
    if (!ask_server(
            lsp::Question::References, word.begin(),
            [this, name, by_name](const lsp::Answer& answer) {
                if (answer.places.empty()) {
                    by_name();
                    return;
                }
                std::map<std::filesystem::path, std::map<std::size_t, std::string>> files;
                for (const auto& place : answer.places) files[place.path][place.line] = place.text;
                std::vector<project::FileHits> hits;
                for (auto& [path, lines] : files) {
                    std::string shown = project_.relative(path);
                    if (shown.empty()) shown = base::path_to_utf8(path);
                    auto& one = hits.emplace_back(project::FileHits{std::move(shown), {}});
                    for (auto& [line, text] : lines) {
                        const std::size_t end = base::floor_boundary(text, kMostShown);
                        one.hits.push_back({.line = line + 1,
                                            .text = text.substr(0, end),
                                            .shortened = end < text.size(),
                                            .matches = {}});
                    }
                }
                remember_place();
                if (auto pattern = search::Pattern::compile(
                        {.text = name, .regex = false, .match_case = true, .whole_word = true}))
                    result_pattern_ = *pattern;
                project_.list(name + " を使っている所 (言語サーバー)", hits, results_page());
            }))
        by_name();
}

void App::open_symbol_palette() {
    if (!symbols_.index()) {
        show_notice(ui::Tone::Neutral, symbols_.building()
                                           ? "索引を作っています。少し待ってください"
                                           : "フォルダーを開くと、名前で探せます");
        return;
    }
    const auto places = std::make_shared<std::vector<analysis::Place>>();
    ui::Palette::Request request{.placeholder = "型や関数の名前",
                                 .choices = {},
                                 .done = {},
                                 .changed = {},
                                 .filtered = true};
    request.changed = [this, places](const std::string& query) {
        symbols_.search(query, 200,
                        [this, weak = std::weak_ptr(places)](std::vector<analysis::Place> found) {
                            // 窓を閉じたあとや、別の窓に替わったあとに届いたものは使わない。
                            const auto places = weak.lock();
                            if (!places) return;
                            *places = std::move(found);
                            std::vector<ui::Palette::Choice> choices;
                            for (const auto& place : *places) choices.push_back(choice_of(place));
                            palette_.show(std::move(choices));
                            dirty_ = true;
                        });
    };
    request.done = [this, places](std::optional<std::size_t> choice, const std::string&) {
        if (!choice || *choice >= places->size()) return;
        deferred_.emplace_back([this, place = (*places)[*choice]] {
            remember_place();
            jump(place.file->path, place.get().line, place.get().column);
        });
    };
    palette_.open(std::move(request));
    palette_.set_query({});
}

void App::open_outline_palette() {
    const std::string language = appearance_.language(file()).name;
    if (!syntax::Grammar::known(language)) {
        show_notice(ui::Tone::Neutral, "この言語の定義の一覧は、まだ出せません");
        return;
    }
    pool_.submit(base::Priority::High, [this, language, text = file().document().text(),
                                        weak = std::weak_ptr(files_[active_])] {
        const auto found = std::make_shared<const syntax::Outline>(
            syntax::outline(*syntax::Grammar::find(language), text, {}));
        mailbox_.post([this, found, weak] {
            if (weak.lock() != files_[active_]) return;
            ui::Palette::Request request{
                .placeholder = "このファイルの定義", .choices = {}, .done = {}, .changed = {}};
            for (const auto& symbol : found->symbols) {
                std::string title(found->scope(symbol));
                if (!title.empty()) title += "::";
                request.choices.push_back({title + std::string(found->name(symbol)),
                                           std::string(syntax::to_string(symbol.kind)) + "  " +
                                               std::to_string(symbol.line + 1),
                                           {}});
            }
            request.done = [this, found](std::optional<std::size_t> choice, const std::string&) {
                if (!choice) return;
                deferred_.emplace_back([this, line = found->symbols[*choice].line] {
                    go_to(std::to_string(line + 1), true);
                });
            };
            remember_place();
            palette_.open(std::move(request));
            dirty_ = true;
        });
    });
}

void App::open_overview() {
    if (!project_.files() || !symbols_.index()) {
        show_notice(ui::Tone::Neutral, symbols_.building()
                                           ? "索引を作っています。少し待ってください"
                                           : "フォルダーを開くと、概要を出せます");
        return;
    }
    pool_.submit(
        base::Priority::Normal, [this, files = project_.files(), index = symbols_.index()] {
            auto text = analysis::to_markdown(analysis::overview(*files, *index),
                                              base::path_to_utf8(files->root.filename()), 200);
            mailbox_.post([this, text = std::move(text)] {
                const auto page = session::FileSession::scratch(services_, "プロジェクトの概要");
                page->start_output(text);
                page->finish_output();
                remember_place();
                add(page);
            });
        });
}

} // namespace velox::app
