// Domain: application
// 1 フレームの組み立て。
#include "app.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace velox::app {
namespace {

/// 1234567 を 1,234,567 と書く。
std::string grouped(std::size_t value) {
    std::string out = std::to_string(value);
    for (std::size_t at = out.size(); at > 3;) {
        at -= 3;
        out.insert(at, 1, ',');
    }
    return out;
}

} // namespace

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
    const std::string path = active.path().empty() ? std::string("まだ保存していません")
                                                   : base::path_to_utf8(active.path());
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
    chrome.right.push_back({appearance_.language(active).name, {}});
    chrome.notice = notice_;
    return chrome;
}

void App::declare(const ui::Extent& extent, ui::Margins& margins) {
    tela::Document document;
    margins = ui::declare_chrome(document, chrome(), extent);
    const bool in_field = palette_.is_open();
    palette_.declare(document, extent,
                     in_field ? std::string_view(preedit_.text) : std::string_view(),
                     panel_.field_caret());
    panel_.declare(std::move(document));
    if (in_field) panel_.focus(std::string(ui::Palette::kField));
}

std::expected<render::FrameReport, std::string> App::draw() {
    dirty_ = false;
    const auto [width, height] = window_.pixel_size();
    if (width == 0 || height == 0) return render::FrameReport{};
    auto& active = file();
    const auto style = appearance_.style(active);
    const auto look = appearance_.look();
    panel_.arrange(width, height, look);
    ui::Margins margins;
    declare(extent(), margins);
    const float top = std::round(margins.top * look.scale);
    const float bottom = std::round(margins.bottom * look.scale);
    scene_.reset(static_cast<float>(width), static_cast<float>(height), style.theme->background);
    const scene::Rect area{0, top, static_cast<float>(width),
                           std::max(0.0F, static_cast<float>(height) - top - bottom)};
    view_.arrange(area, style, active);
    const bool in_field = palette_.is_open();
    view_.draw(scene_, style, active, in_field ? view::Preedit{} : preedit_,
               !in_field && focused_ && caret_shown_);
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
