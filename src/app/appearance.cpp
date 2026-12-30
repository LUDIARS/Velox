// Domain: application
#include "appearance.h"

#include "velox/text/mapped_file.h"

#include <algorithm>
#include <cmath>

namespace velox::app {

Appearance::Appearance(std::filesystem::path settings_file)
    : file_(settings_file.empty() ? settings::settings_path() : std::move(settings_file)),
      settings_(settings::defaults()) {}

std::vector<std::string> Appearance::load() {
    stamp_ = session::stamp_of(file_);
    if (!stamp_.exists) {
        settings_ = settings::defaults();
        return {};
    }
    const auto file = text::MappedFile::open(file_);
    if (!file) return {std::string(text::to_string(file.error()))};
    auto loaded = settings::parse(file->bytes());
    settings_ = std::move(loaded.settings);
    measure();
    return std::move(loaded.problems);
}

void Appearance::set_scale(float scale) {
    scale_ = scale;
    measure();
}

void Appearance::zoom(int steps) {
    zoom_ = steps == 0 ? 0 : zoom_ + steps;
    measure();
}

bool Appearance::load_fonts() {
    std::vector<std::shared_ptr<const render::FontSource>> fonts;
    // 升目の大きさを決めるので、最初の 1 つだけはここで読む。残りは、その字が要るときに読む。
    const auto add = [&](const std::vector<std::string>& names) {
        for (const auto& name : names) {
            auto& font = known_[name];
            if (!font) font = std::make_shared<const render::FontSource>(name);
            if (std::ranges::contains(fonts, font)) continue;
            if (!fonts.empty() || font->face() != nullptr) fonts.push_back(font);
        }
    };
    add(settings_.fonts);
    // 設定した名前が 1 つも見つからなければ、既定のフォントを使う。
    if (fonts.empty()) add(render::default_fonts());
    add(settings_.fallback_fonts.empty() ? render::fallback_fonts() : settings_.fallback_fonts);
    if (fonts == fonts_) return false;
    fonts_ = std::move(fonts);
    measure();
    return true;
}

void Appearance::measure() {
    if (fonts_.empty()) return;
    const float wanted = std::clamp(settings_.font_size + static_cast<float>(zoom_),
                                    settings::kMinFontSize, settings::kMaxFontSize);
    zoom_ = static_cast<int>(std::lround(wanted - settings_.font_size));
    const float size = std::round(wanted * scale_);
    const auto& face = *fonts_.front()->face();
    const auto cell = face.metrics(size);
    const float height = cell.ascent + cell.descent;
    metrics_.size = size;
    metrics_.scale = scale_;
    metrics_.cell = std::max(1.0F, std::round(cell.advance));
    metrics_.line = std::max(std::ceil(height), std::round(size * settings_.line_height));
    metrics_.baseline = std::round((metrics_.line - height) / 2 + cell.ascent);
    const auto unit = face.metrics(100);
    shape_ = {
        .advance = unit.advance / 100, .ascent = unit.ascent / 100, .descent = unit.descent / 100};
}

const settings::Language& Appearance::language(const session::FileSession& file) const {
    return settings_.language_for(file.path());
}

view::Style Appearance::style(const session::FileSession& file) const {
    const auto& screen = settings::info(settings_.screen);
    return {.theme = &theme(),
            .metrics = metrics_,
            .line_numbers = screen.line_numbers && settings_.line_numbers,
            .relative_numbers = settings_.relative_line_numbers,
            .show_ruler = screen.ruler && settings_.show_ruler,
            .current_line = screen.current_line,
            .underline = screen.underline,
            .marks = screen.marks,
            .fine_ruler = screen.fine_ruler,
            .scrollbar = screen.scrollbar,
            .rulers = screen.column_lines ? settings_.rulers : std::vector<int>(),
            .wrap = settings_.wrap,
            .tab_width = language(file).tab_width};
}

ui::Look Appearance::look() const {
    return {.theme = &theme(), .font = shape_, .font_size = 13, .scale = scale_};
}

} // namespace velox::app
