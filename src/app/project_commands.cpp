// Domain: application
// プロジェクト全体の検索と、名前でファイルを開く操作。
#include "app.h"
#include "text_format.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <utility>

namespace velox::app {

void App::open_project_find() {
    open_find(false);
    find_project_ = true;
    if (project_.root().empty() && !file().path().empty()) project_.adopt(file().path());
}

void App::run_project_find() {
    const auto& query = find_.query();
    if (project_.root().empty()) {
        show_notice(
            ui::Tone::Warning, "先にフォルダーを開いてください",
            {answer("フォルダーを開く", [this] { execute(settings::Command::OpenFolder); })});
        return;
    }
    auto pattern = search::Pattern::compile(query);
    if (!pattern) return; // 誤りは帯に出ている
    find_.remember();
    std::map<std::string, text::Text> unsaved;
    for (const auto& open : files_)
        if (open->modified() && !open->is_scratch())
            if (std::string path = project_.relative(open->path()); !path.empty())
                unsaved.emplace(std::move(path), open->document().text());
    const auto results = results_page();
    result_pattern_ = *pattern;
    project_.search(*pattern,
                    query.text + (include_.empty() ? std::string() : " (" + include_ + ")"),
                    include_, std::move(unsaved), results, [this] { dirty_ = true; });
    find_.close();
    panel_.blur();
}

std::shared_ptr<session::FileSession> App::results_page() {
    auto results = project_.results();
    if (!results || std::ranges::find(files_, results) == files_.end()) {
        results = session::FileSession::scratch(services_, "検索の結果");
        add(results);
    } else {
        activate(static_cast<std::size_t>(std::ranges::find(files_, results) - files_.begin()));
    }
    return results;
}

void App::toggle_preview() {
    if (preview_.is_open()) {
        preview_.close();
        return;
    }
    if (appearance_.language(file()).name != "Markdown") {
        show_notice(ui::Tone::Neutral, "Markdown のファイル (.md) を開いてから使ってください");
        return;
    }
    if (platform::WebView::available())
        preview_.open(window_, files_[active_], appearance_.theme(), project_.root());
    else
        preview_.export_page(files_[active_], appearance_.theme(),
                             std::make_shared<const std::vector<settings::Language>>(
                                 appearance_.settings().languages));
}

void App::open_link(const std::string& target) {
    const auto from = preview_.file();
    if (platform::open_external(target) || !from) return;
    const auto linked = linked_file(target, from->path(), project_.root());
    if (linked.empty()) {
        show_notice(ui::Tone::Warning, target + " は見つかりません");
        return;
    }
    remember_place();
    open(linked);
}

void App::open_quick_open() {
    if (project_.root().empty()) {
        execute(settings::Command::OpenFolder);
        return;
    }
    const auto show = [this] {
        const auto files = project_.files();
        ui::Palette::Request request{
            .placeholder = "ファイルの名前", .choices = {}, .done = {}, .changed = {}};
        request.choices.reserve(files->paths.size());
        for (const auto& path : files->paths) {
            const std::size_t slash = path.rfind('/');
            const bool top = slash == std::string::npos;
            request.choices.push_back({top ? path : path.substr(slash + 1),
                                       top ? std::string() : path.substr(0, slash), path});
        }
        request.done = [this, files](std::optional<std::size_t> choice, const std::string&) {
            if (choice)
                deferred_.emplace_back(
                    [this, path = files->root / base::path_from_utf8(files->paths[*choice])] {
                        remember_place();
                        open(path);
                    });
        };
        palette_.open(std::move(request));
        dirty_ = true;
    };
    // 前に作った一覧をすぐ見せ、裏で作り直しておく。
    if (project_.files()) {
        show();
        project_.refresh();
    } else {
        project_.refresh(show);
    }
}

void App::open_location(const project::Location& location) {
    remember_place();
    if (!open(project_.root() / base::path_from_utf8(location.path))) return;
    if (location.line > 0) go_to(std::to_string(location.line), true);
}

void App::open_result() {
    if (review_.is_review(file())) {
        adopt_review(false);
        return;
    }
    if (!project_.is_results(file())) return;
    const auto place =
        project::location_at(file().document().text(), file().document().selection().head);
    if (place)
        open_location(*place);
    else
        show_notice(ui::Tone::Neutral, place.error());
}

void App::step_result(bool forward) {
    if (review_.is_review(file())) {
        step_review(forward);
        return;
    }
    if (const auto place = project_.step(forward)) open_location(*place);
}

void App::apply_results() {
    project_.apply([this](const project::ApplySummary& summary) {
        dirty_ = true;
        std::string text = grouped(summary.files) + " ファイルの " + grouped(summary.lines) +
                           " 行を書き換えました";
        if (!summary.conflicts.empty())
            text += "。書けなかった所が " + grouped(summary.conflicts.size()) +
                    " か所あります: " + summary.conflicts.front();
        show_notice(summary.conflicts.empty() ? ui::Tone::Good : ui::Tone::Warning,
                    std::move(text));
    });
}

} // namespace velox::app
