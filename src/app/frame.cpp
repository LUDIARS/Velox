// Domain: application
// 1 フレームの組み立て。
#include "app.h"
#include "text_format.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace velox::app {
std::string App::position_text() {
    const auto& document = file().document();
    const auto& text = document.text();
    const std::size_t head = document.selection().head;
    if (!text.counted()) return "行を数えています";
    const std::size_t line = text.line_of(head);
    const std::size_t inside = head - text.line_start(line);
    const std::string number = "行 " + grouped(line + 1);
    // とても長い行では桁を数えず、行頭からの長さを出す。
    if (inside > layout::kLongLine) return number + "、" + grouped(inside) + " バイト目";
    const layout::Options wide{
        .columns = 1 << 20, .tab_width = file().viewport().options().tab_width, .wrap = false};
    return number + "、桁 " +
           std::to_string(layout::column_of(text, layout::row_at(text, head, wide), head, wide) +
                          1);
}

ui::Chrome App::chrome() {
    ui::Chrome chrome;
    chrome.theme = &appearance_.theme();
    chrome.tools = tools();
    chrome.show_tabs = screen().tabs;
    chrome.show_status = screen().status;
    const auto later = [this](auto action) {
        return [this, action] { deferred_.emplace_back(action); };
    };
    for (std::size_t i = 0; i < files_.size(); ++i)
        chrome.tabs.push_back({files_[i]->name(), files_[i]->modified(), i == active_});
    chrome.choose_tab = [this](std::size_t i) {
        deferred_.emplace_back([this, i] { activate(i); });
    };
    chrome.close_tab = [this](std::size_t i) {
        deferred_.emplace_back([this, i] { request_close(i); });
    };
    auto& active = file();
    const auto& document = active.document();
    const std::string path =
        project_.is_results(active)
            ? std::string("Ctrl+Enter かダブルクリックで開く。直して Ctrl+S で元のファイルに反映")
        : review_.is_review(active) ? "採用していないまとまり: " + grouped(review_.waiting()) +
                                          "。採用しても、保存するまでファイルは変わりません"
        : active.path().empty() ? std::string("まだ保存していません")
                                : base::path_to_utf8(active.path());
    if (voice_.active())
        chrome.left.push_back(
            {voice_.status() + "。Esc でやめる", later([this] { voice_.stop(); })});
    const std::string hint = hot_tool_text();
    if (!hint.empty())
        chrome.left.push_back({hint, {}});
    else
        chrome.left.push_back({active.saving() ? "保存しています: " + path : path, {}});
    if (!document.selection().empty())
        chrome.right.push_back(
            {grouped(document.selection().end() - document.selection().begin()) + " バイトを選択",
             {}});
    chrome.right.push_back({position_text(), later([this] { open_line_prompt(); })});
    chrome.right.push_back({document.text().counted()
                                ? grouped(document.text().line_count()) + " 行"
                                : "≈" + grouped(active.estimated_lines()) + " 行",
                            {}});
    chrome.right.push_back({std::string(text::to_string(active.encoding())),
                            later([this] { open_encoding_palette(); })});
    chrome.right.push_back({std::string(text::to_string(active.line_ending())),
                            later([this] { open_line_ending_palette(); })});
    const auto& language = appearance_.language(active);
    chrome.right.push_back(
        {language.name + (servers_.ready(active, language) ? " + " + Servers::name(language) : ""),
         {}});
    chrome.right.push_back({"見た目", later([this] {
                                open_look_palette();
                                dirty_ = true;
                            })});
    chrome.notice = notice_;
    return chrome;
}

ui::FindBar App::find_bar() {
    const auto later = [this](auto action) {
        return [this, action] { deferred_.emplace_back(action); };
    };
    const auto& query = find_.query();
    ui::FindBar bar;
    bar.query = query.text;
    bar.replacement = find_.replacement;
    bar.status = find_.status(file());
    bar.failed = find_.failed();
    bar.replacing = replacing_;
    bar.project = find_project_;
    if (find_project_) {
        bar.replacement = include_;
        bar.status = find_.failed()            ? bar.status
                     : project_.root().empty() ? "フォルダーを開いていません"
                                               : base::path_to_utf8(project_.root());
    }
    bar.run = later([this] { run_project_find(); });
    bar.match_case = query.match_case;
    bar.whole_word = query.whole_word;
    bar.regex = query.regex;
    bar.on_query = [this](const std::string& text) {
        change_query([&](search::Query& changed) { changed.text = text; });
    };
    bar.on_replacement = [this](const std::string& text) {
        (find_project_ ? include_ : find_.replacement) = text;
    };
    bar.toggle_case = later([this] { execute(settings::Command::FindCase); });
    bar.toggle_word = later([this] { execute(settings::Command::FindWord); });
    bar.toggle_regex = later([this] { execute(settings::Command::FindRegex); });
    bar.suggest = later([this] { open_pattern_palette(); });
    bar.previous = later([this] { step_find(false); });
    bar.next = later([this] { step_find(true); });
    bar.close = later([this] { find_.close(); });
    bar.replace_one = later([this] {
        if (file().complete()) find_.replace_one(file());
    });
    bar.replace_all = later([this] {
        if (!file().complete()) return;
        find_.replace_all(files_[active_], [this](std::size_t count) {
            show_notice(ui::Tone::Good, grouped(count) + " か所を置き換えました");
        });
    });
    return bar;
}

float App::side_width(float window) { return std::clamp(window * 0.4F, 200.0F, 700.0F); }

void App::draw_side(const view::Style& style, const ui::Margins& margins, float width, float height,
                    float scale) {
    auto look = style;
    look.wrap = true;
    look.current_line = false;
    look.line_numbers = false;
    look.show_ruler = false;
    look.rulers.clear();
    const float top = std::round(margins.top * scale);
    const float bottom = std::round(margins.bottom * scale);
    side_.view.arrange({side_left_, top, width - side_left_, std::max(0.0F, height - top - bottom)},
                       look, side_.log());
    view::Decoration decoration;
    decoration.colors = side_.colors();
    side_.view.draw(scene_, look, side_.log(), {}, decoration, false);
    scene_.fill(
        {side_left_, top, std::max(1.0F, std::round(scale)), std::max(0.0F, height - top - bottom)},
        style.theme->panel_border);
}

void App::declare(const ui::Extent& extent, ui::Margins& margins, ui::Margins& side_margins) {
    tela::Document document;
    auto parts = chrome();
    if (screen().menu) parts.above = menu_.declare_headings(document, extent);
    margins = ui::declare_chrome(document, parts, extent);
    const bool palette = palette_.is_open();
    if (find_.is_open()) {
        auto bar = find_bar();
        // 変換中の文字は、焦点のある欄のカーソルの位置に挟んで見せる。
        if (!palette && !preedit_.text.empty()) {
            const std::size_t caret = panel_.field_caret();
            if (panel_.focused() == ui::FindBar::kQuery)
                bar.query.insert(std::min(caret, bar.query.size()), preedit_.text);
            if (panel_.focused() == ui::FindBar::kReplacement)
                bar.replacement.insert(std::min(caret, bar.replacement.size()), preedit_.text);
        }
        margins.top += ui::declare_find_bar(document, bar, extent, margins.top);
    }
    if (side_.open) {
        auto bar = side_bar();
        if (!palette && !preedit_.text.empty() && panel_.focused() == ui::SideBar::kInput)
            bar.input.insert(std::min(panel_.field_caret(), bar.input.size()), preedit_.text);
        const float width = side_width(extent.width);
        side_margins = ui::declare_side_bar(document, bar, extent, width, margins);
        side_margins.top += margins.top;
        side_margins.bottom += margins.bottom;
    }
    palette_.declare(document, extent,
                     palette ? std::string_view(preedit_.text) : std::string_view(),
                     panel_.field_caret());
    menu_.declare(document, extent);
    panel_.declare(std::move(document));
    if (palette)
        panel_.focus(std::string(ui::Palette::kField));
    else if (!wanted_focus_.empty())
        panel_.focus(wanted_focus_);
    wanted_focus_.clear();
    panel_stale_ = false;
}

void App::refresh_panel() {
    const bool fields = panel_.has_focus() || palette_.is_open() || find_.is_open() || side_.open ||
                        !wanted_focus_.empty();
    if (std::exchange(panel_stale_, true) && fields) {
        ui::Margins ignored;
        ui::Margins side_ignored;
        declare(extent(), ignored, side_ignored);
        panel_stale_ = true;
    }
}

std::expected<render::FrameReport, std::string> App::draw() {
    dirty_ = false;
    const auto [width, height] = window_.pixel_size();
    if (width == 0 || height == 0) return render::FrameReport{};
    auto& active = file();
    if (!find_project_) find_.refresh(files_[active_]);
    const auto style = appearance_.style(active);
    const auto look = appearance_.look();
    panel_.arrange(width, height, look);
    ui::Margins margins;
    ui::Margins side_margins;
    declare(extent(), margins, side_margins);
    const float top = std::round(margins.top * look.scale);
    const float bottom = std::round(margins.bottom * look.scale);
    scene_.reset(static_cast<float>(width), static_cast<float>(height), style.theme->background);
    side_left_ = static_cast<float>(width);
    if (side_.open)
        side_left_ -= std::round(side_width(static_cast<float>(width) / look.scale) * look.scale);
    // プレビューは、残りの右半分に置く。
    preview_left_ = preview_.is_open() ? std::round(side_left_ / 2) : side_left_;
    if (preview_.is_open()) {
        preview_.set_theme(*style.theme);
        // Web の画面は別のウィンドウで、いつも手前に出る。操作を選ぶ窓が開いている間は隠す。
        preview_.place({preview_left_, top, side_left_ - preview_left_,
                        std::max(0.0F, static_cast<float>(height) - top - bottom)},
                       !palette_.is_open());
    }
    const scene::Rect area{0, top, preview_left_,
                           std::max(0.0F, static_cast<float>(height) - top - bottom)};
    view_.arrange(area, style, active);
    const bool in_field = panel_.has_focus();
    const auto [begin, end] = view_.visible_range(active);
    view::Decoration decoration;
    if (result_pattern_ && project_.is_results(active)) {
        for (const auto& match :
             search::find_lines(active.document().text(), *result_pattern_, begin, end))
            decoration.marks.push_back({match.begin, match.end, false});
    } else if (find_.is_open() && !find_project_) {
        decoration.marks = find_.marks(active, begin, end);
        decoration.ticks = find_.ticks();
    }
    if (!project_.is_results(active))
        decoration.colors =
            colors_.spans(files_[active_], appearance_.language(active), {begin, end});
    if (review_.is_review(active)) {
        decoration.colors = review_.colors();
        decoration.bands = review_.bands();
    }
    if (ghost_fresh()) decoration.ghost.text = ghost_.text;
    if (voice_.active() && voice_.mode() == Voice::Mode::Dictate && !in_field &&
        !voice_.partial().empty())
        decoration.ghost.text = spoken_text(voice_.partial());
    view_.draw(scene_, style, active, in_field ? view::Preedit{} : preedit_, decoration,
               !in_field && !side_.focused && focused_ && caret_shown_);
    if (side_.open)
        draw_side(style, side_margins, static_cast<float>(width), static_cast<float>(height),
                  look.scale);
    panel_.draw(scene_);
    const auto caret = in_field ? panel_.caret() : view_.caret_area();
    window_.set_text_area(platform::TextArea{caret.x, caret.y, caret.width, caret.height});
    update_title();
    const auto report = renderer_->draw(scene_);
    if (!report) return std::unexpected(std::string(render::to_string(report.error())));
    if (!report->presented)
        dirty_ = true;
    else
        input_at_.reset();
    return *report;
}

} // namespace velox::app
