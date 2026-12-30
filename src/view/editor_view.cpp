// Domain: view
#include "velox/view/editor_view.h"

#include "velox/base/newline.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace velox::view {
namespace {

using scene::Rect;
using scene::Scene;
using text::Text;

int digits(std::size_t value) noexcept {
    int count = 1;
    while (value >= 10) {
        value /= 10;
        ++count;
    }
    return count;
}

/// 先頭に見えている段の行番号 (1 始まり)。数え終わるまでは、近ければ数え、遠ければ見積もる。
struct FirstLine {
    std::size_t number = 1;
    bool exact = true;
};
FirstLine first_line(const Text& text, std::size_t top, std::size_t estimated) {
    if (text.counted()) return {text.line_of(top) + 1, true};
    constexpr std::size_t kNear = 1 << 20;
    if (top <= kNear) {
        std::size_t count = 0;
        text.for_each_chunk(0, top, [&](std::string_view chunk) {
            count += base::count_newlines(chunk);
            return true;
        });
        return {count + 1, true};
    }
    const double portion = static_cast<double>(top) / static_cast<double>(text.size());
    return {static_cast<std::size_t>(portion * static_cast<double>(estimated)) + 1, false};
}

/// 段の中の [begin, end) を塗る範囲の桁。
std::pair<int, int> columns(const Text& text, const layout::Row& row, std::size_t begin,
                            std::size_t end, const layout::Options& options) {
    const int first =
        begin <= row.begin ? 0 : layout::column_of(text, row, std::min(begin, row.end), options);
    const int last = layout::column_of(text, row, std::min(end, row.end), options);
    return {first, last};
}

/// 改行や空白の記号の色。本文より目立たせない。
scene::Color theme_mark(const Style& style) noexcept {
    return scene::with_alpha(style.theme->muted, 170);
}

/// at に length バイトの文字を挟んだ本文での colors。
std::vector<syntax::Span> with_gap(std::span<const syntax::Span> colors, std::size_t at,
                                   std::size_t length) {
    std::vector<syntax::Span> out;
    out.reserve(colors.size() + 1);
    for (const auto& span : colors) {
        if (span.begin < at) out.push_back({span.begin, std::min(span.end, at), span.role});
        if (span.end > at)
            out.push_back({std::max(span.begin, at) + length, span.end + length, span.role});
    }
    return out;
}

} // namespace

void EditorView::arrange(const Rect& area, const Style& style, session::FileSession& file) {
    const Metrics& m = style.metrics;
    area_ = area;
    const float bar = style.scrollbar ? std::round(12 * m.scale) : 0;
    const float ruler = style.show_ruler ? std::round(m.line * 0.8F) : 0;
    const auto& text = file.document().text();
    const std::size_t lines = text.counted() ? text.line_count() : file.estimated_lines();
    const float numbers =
        style.line_numbers ? static_cast<float>(std::max(digits(lines), 3) + 3) * m.cell : m.cell;
    const float gutter = std::min(std::round(numbers), area.width * 0.5F);
    ruler_ = {area.x + gutter, area.y, std::max(0.0F, area.width - gutter - bar), ruler};
    gutter_ = {area.x, area.y + ruler, gutter, std::max(0.0F, area.height - ruler)};
    text_ = {area.x + gutter, area.y + ruler, ruler_.width, gutter_.height};
    scrollbar_ = {area.x + area.width - bar, area.y, bar, area.height};
    auto& viewport = file.viewport();
    const auto columns = static_cast<int>(text_.width / m.cell);
    const bool rewrap = viewport.options().wrap != style.wrap ||
                        viewport.options().tab_width != style.tab_width ||
                        viewport.options().columns != std::max(columns, 1);
    if (viewport.options().wrap != style.wrap) viewport.set_wrap(style.wrap);
    viewport.set_tab_width(style.tab_width);
    viewport.resize(columns, static_cast<int>(text_.height / m.line));
    if (rewrap) viewport.settle(text, viewport.top());
}

void EditorView::draw_ruler(Scene& scene, const Style& style, int left, int caret_column) const {
    const Metrics& m = style.metrics;
    const auto& theme = *style.theme;
    const float line = std::max(1.0F, std::round(m.scale));
    const int count = static_cast<int>(text_.width / m.cell) + 1;
    // 桁の縦線は本文の下に敷く。
    for (const int column : style.rulers)
        if (column > left && column <= left + count)
            scene.fill({std::round(text_.x + static_cast<float>(column - left) * m.cell), text_.y,
                        line, text_.height},
                       theme.ruler);
    if (!style.show_ruler) return;
    scene.push_clip(ruler_);
    const float size = std::round(m.size * 0.72F);
    const float cell = m.cell * size / m.size;
    const float bottom = ruler_.y + ruler_.height;
    if (style.fine_ruler) {
        scene.fill({ruler_.x, bottom - line, ruler_.width, line}, theme.ruler);
        for (int column = left; column <= left + count; ++column)
            scene.fill({std::round(ruler_.x + static_cast<float>(column - left) * m.cell),
                        bottom - ruler_.height * 0.2F, line, ruler_.height * 0.2F},
                       theme.ruler);
    }
    for (int column = left / 5 * 5; column <= left + count; column += 5) {
        const float x = std::round(ruler_.x + static_cast<float>(column - left) * m.cell);
        const bool labelled = column % 10 == 0;
        scene.fill(
            {x, bottom - ruler_.height * (labelled ? 0.35F : 0.2F), line, ruler_.height * 0.35F},
            theme.ruler);
        if (!labelled || column == 0) continue;
        const std::string label = std::to_string(column);
        scene.text(label, x - cell * static_cast<float>(label.size()) - line,
                   bottom - ruler_.height * 0.28F, cell, size, theme.muted);
    }
    const float x = ruler_.x + static_cast<float>(caret_column - left) * m.cell;
    scene.fill({x, bottom - 2 * line, m.cell, 2 * line}, theme.accent);
    scene.pop_clip();
}

void EditorView::draw_numbers(Scene& scene, const Style& style, const session::FileSession& file,
                              const Text& text, std::size_t caret,
                              std::optional<std::size_t> caret_row) {
    if (!style.line_numbers || rows_.empty()) return;
    const Metrics& m = style.metrics;
    const auto& theme = *style.theme;
    auto [number, exact] = first_line(text, rows_.front().begin, file.estimated_lines());
    // 相対行番号は、カーソルの行の番号が分かるときだけ使う。
    const bool relative = style.relative_numbers && text.counted();
    const std::size_t caret_number = relative ? text.line_of(caret) + 1 : 0;
    // カーソルのある行の、最初の段。巨大な行でも行の端を探しに行かないように、見えている段だけで決める。
    while (caret_row && *caret_row > 0 && !rows_[*caret_row].starts_line) --*caret_row;
    scene.push_clip(gutter_);
    if (style.fine_ruler)
        scene.fill({std::round(gutter_.x + gutter_.width - m.cell * 0.75F), gutter_.y,
                    std::max(1.0F, std::round(m.scale)), gutter_.height},
                   theme.ruler);
    float y = text_.y - static_cast<float>(file.viewport().hidden()) * m.line;
    bool first = true;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = rows_[i];
        if (row.starts_line && !first) ++number;
        if (row.starts_line || first) {
            const bool here = caret_row == i;
            const std::size_t shown =
                relative && !here
                    ? (number > caret_number ? number - caret_number : caret_number - number)
                    : number;
            const std::string label = (exact ? "" : "≈") + std::to_string(shown);
            const float x =
                gutter_.x + gutter_.width - m.cell * static_cast<float>(scene::cells_in(label) + 2);
            if (row.starts_line)
                scene.text(label, x, y + m.baseline, m.cell, m.size,
                           here ? theme.active_number : theme.muted);
        }
        first = false;
        y += m.line;
    }
    scene.pop_clip();
}

void EditorView::draw_row(Scene& scene, const Style& style, const Text& text,
                          const layout::Row& row, float y, const layout::Options& options, int left,
                          std::span<const syntax::Span> colors) {
    const Metrics& m = style.metrics;
    layout::shape(text, row, options, left, left + options.columns + 1, glyphs_);
    auto span = std::ranges::upper_bound(colors, row.begin, {}, &syntax::Span::end);
    for (const auto& glyph : glyphs_) {
        if (style.marks && (glyph.value == U'\t' || glyph.value == U'\u3000')) {
            const float x = text_.x + static_cast<float>(glyph.column - left) * m.cell;
            const float line = std::max(1.0F, std::round(m.scale));
            const float width = static_cast<float>(glyph.cells) * m.cell;
            if (glyph.value == U'\t')
                scene.glyph(U'^', x, y + m.baseline, m.cell, m.size, theme_mark(style));
            else
                scene.frame({x + 2 * line, y + m.line * 0.25F, width - 4 * line, m.line * 0.55F},
                            theme_mark(style), line);
            continue;
        }
        if (glyph.value <= U' ') continue;
        const std::size_t at = row.begin + glyph.offset;
        while (span != colors.end() && span->end <= at) ++span;
        const auto role =
            span != colors.end() && span->begin <= at ? span->role : syntax::Role::Plain;
        const int column = glyph.cells == 0 ? glyph.column - 1 : glyph.column;
        scene.glyph(glyph.value, text_.x + static_cast<float>(column - left) * m.cell,
                    y + m.baseline, static_cast<float>(glyph.cells) * m.cell, m.size,
                    settings::color_of(*style.theme, role));
    }
}

void EditorView::draw_marks(Scene& scene, const Style& style, const layout::Row& row, float y,
                            int left) const {
    if (!row.ends_line) return;
    // 段の終わりが見えているかは、直前に並べた文字で分かる。長い行を端まで読まない。
    int end_column = 0;
    if (row.end > row.begin) {
        if (glyphs_.empty() || row.begin + glyphs_.back().offset + glyphs_.back().length != row.end)
            return;
        end_column = glyphs_.back().column + glyphs_.back().cells;
    }
    const Metrics& m = style.metrics;
    const float x = text_.x + static_cast<float>(end_column - left) * m.cell;
    if (!row.has_next)
        scene.text("[EOF]", x, y + m.baseline, m.cell, m.size, style.theme->accent);
    else // CRLF と LF を見分けられるようにする
        scene.glyph(row.next - row.end > 1 ? U'↵' : U'↓', x, y + m.baseline, m.cell, m.size,
                    theme_mark(style));
}

void EditorView::draw_ghost(Scene& scene, const Style& style, std::string_view text, float x,
                            float y, float left) const {
    const Metrics& m = style.metrics;
    const auto& theme = *style.theme;
    // 1 行目はカーソルに続けて、残りはすぐ下に重ねて出す。
    for (bool first = true; !text.empty(); first = false) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        std::string line(text.substr(0, end));
        while (line.ends_with('\r')) line.pop_back();
        for (std::size_t tab = 0; (tab = line.find('\t', tab)) != std::string::npos;)
            line.replace(tab, 1, static_cast<std::size_t>(style.tab_width), ' ');
        scene.fill(first ? Rect{x, y, static_cast<float>(scene::cells_in(line)) * m.cell, m.line}
                         : Rect{text_.x, y, text_.width, m.line},
                   first ? theme.background : theme.panel);
        scene.text(line, first ? x : left, y + m.baseline, m.cell, m.size, theme.muted);
        text.remove_prefix(std::min(end + 1, text.size()));
        y += m.line;
    }
}

void EditorView::draw(Scene& scene, const Style& style, const session::FileSession& file,
                      const Preedit& preedit, const Decoration& decoration, bool show_caret) {
    const Metrics& m = style.metrics;
    const auto& theme = *style.theme;
    const auto& viewport = file.viewport();
    const auto& options = viewport.options();
    const auto selection = file.document().selection();
    // 変換中の文字は、カーソルの位置に入れた仮の版を描く。
    const bool composing = !preedit.text.empty();
    const Text text = composing ? file.document().text().insert(selection.head, preedit.text)
                                : file.document().text();
    const auto colors = composing ? with_gap(decoration.colors, selection.head, preedit.text.size())
                                  : decoration.colors;
    const std::size_t caret = selection.head + (composing ? preedit.caret : 0);
    viewport.visible(text, rows_);
    visible_bytes_ =
        rows_.empty() ? 1 : std::max<std::size_t>(rows_.back().end - rows_.front().begin, 1);
    const int left = viewport.left();
    const float top = text_.y - static_cast<float>(viewport.hidden()) * m.line;

    // カーソルのある段。折り返しの境目では、次の段の先頭に置く。
    std::optional<std::size_t> caret_row;
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (caret >= rows_[i].begin &&
            (caret < rows_[i].end ||
             (caret >= rows_[i].end && (rows_[i].ends_line || !rows_[i].has_next) &&
              (!rows_[i].has_next || caret < rows_[i].next))))
            caret_row = i;
    const int caret_column =
        caret_row ? layout::column_of(text, rows_[*caret_row],
                                      std::min(caret, rows_[*caret_row].end), options)
                  : 0;

    scene.push_clip(text_);
    if (style.current_line && caret_row && selection.empty() && !composing)
        scene.fill({text_.x, top + static_cast<float>(*caret_row) * m.line, text_.width, m.line},
                   theme.current_line);
    if (style.underline && caret_row) {
        const float thickness = std::max(1.0F, std::round(m.scale));
        scene.fill({text_.x, top + static_cast<float>(*caret_row + 1) * m.line - thickness,
                    text_.width, thickness},
                   theme.ruler);
    }
    scene.pop_clip();
    draw_ruler(scene, style, left, caret_column);
    draw_numbers(scene, style, file, text, caret, caret_row);

    scene.push_clip(text_);
    const auto x_of = [&](int column) {
        return text_.x + static_cast<float>(column - left) * m.cell;
    };
    const float line = std::max(1.0F, std::round(m.scale));
    // 選んでいる範囲が検索の一致そのものなら、選択の色を重ねない。
    const bool on_mark = std::ranges::any_of(decoration.marks, &Mark::current);
    float y = top;
    for (const auto& row : rows_) {
        for (const auto& band : decoration.bands) {
            if (band.begin > row.end || band.end < row.begin) continue;
            auto color = band.kind == Band::Kind::Added ? theme.good : theme.bad;
            color.a = static_cast<std::uint8_t>(color.a / 6);
            scene.fill({text_.x, y, text_.width, m.line}, color);
            break;
        }
        if (!composing)
            for (const auto& mark : decoration.marks) {
                if (mark.begin >= row.end || mark.end <= row.begin) continue;
                const auto [first, last] = columns(text, row, mark.begin, mark.end, options);
                scene.fill({x_of(first), y, static_cast<float>(last - first) * m.cell, m.line},
                           mark.current ? theme.current_match : theme.match);
            }
        if (!composing && !selection.empty() && !on_mark && selection.begin() <= row.end &&
            selection.end() > row.begin) {
            auto [first, last] = columns(text, row, selection.begin(), selection.end(), options);
            if (selection.end() > row.end && row.ends_line && row.has_next)
                ++last; // 改行も選んでいることを見せる
            scene.fill({x_of(first), y, static_cast<float>(last - first) * m.cell, m.line},
                       theme.selection);
        }
        draw_row(scene, style, text, row, y, options, left, colors);
        if (style.marks) draw_marks(scene, style, row, y, left);
        if (composing)
            for (const auto& clause : preedit.clauses) {
                const std::size_t begin = selection.head + clause.begin;
                const std::size_t end = selection.head + clause.end;
                if (begin >= row.end || end <= row.begin) continue;
                const auto [first, last] = columns(text, row, begin, end, options);
                const float thickness = clause.selected ? 2 * line : line;
                scene.fill({x_of(first) + line, y + m.line - thickness - line,
                            static_cast<float>(last - first) * m.cell - 2 * line, thickness},
                           theme.composition);
            }
        y += m.line;
    }
    if (caret_row && decoration.ghost && !composing)
        draw_ghost(scene, style, decoration.ghost.text, x_of(caret_column),
                   top + static_cast<float>(*caret_row) * m.line, x_of(0));
    if (caret_row) {
        caret_ = {std::round(x_of(caret_column)), top + static_cast<float>(*caret_row) * m.line,
                  std::max(1.0F, std::round(2 * m.scale)), m.line};
        if (show_caret) scene.fill(caret_, theme.caret);
    } else {
        caret_ = {text_.x, caret < viewport.top() ? text_.y : text_.y + text_.height - m.line, 1,
                  m.line};
    }
    scene.pop_clip();

    if (!style.scrollbar) return;
    for (const float at : decoration.ticks)
        scene.fill({scrollbar_.x, scrollbar_.y + at * scrollbar_.height, scrollbar_.width,
                    std::max(2.0F, 2 * m.scale)},
                   theme.match);
    const Rect grip = thumb(file);
    const float inset = std::round(3 * m.scale);
    if (grip.height < scrollbar_.height)
        scene.fill({grip.x + inset, grip.y, grip.width - 2 * inset, grip.height}, theme.scrollbar,
                   (grip.width - 2 * inset) / 2);
}

std::pair<std::size_t, std::size_t> EditorView::visible_range(
    const session::FileSession& file) const {
    std::vector<layout::Row> rows;
    file.viewport().visible(file.document().text(), rows);
    return rows.empty() ? std::pair<std::size_t, std::size_t>{}
                        : std::pair{rows.front().begin, rows.back().end};
}

Rect EditorView::thumb(const session::FileSession& file) const {
    const auto size = static_cast<double>(std::max<std::size_t>(file.document().text().size(), 1));
    const double portion = std::min(1.0, static_cast<double>(visible_bytes_) / size);
    const float height =
        std::clamp(static_cast<float>(portion) * scrollbar_.height,
                   std::min(scrollbar_.width * 2, scrollbar_.height), scrollbar_.height);
    const double range = std::max(1.0, size - static_cast<double>(visible_bytes_));
    const double at = std::min(1.0, static_cast<double>(file.viewport().top()) / range);
    return {scrollbar_.x, scrollbar_.y + static_cast<float>(at) * (scrollbar_.height - height),
            scrollbar_.width, height};
}

double EditorView::fraction_at(const session::FileSession& file, float y) const {
    const Rect grip = thumb(file);
    const float room = scrollbar_.height - grip.height;
    if (room <= 0) return 0;
    const auto size = static_cast<double>(std::max<std::size_t>(file.document().text().size(), 1));
    const double at = std::clamp(static_cast<double>((y - scrollbar_.y) / room), 0.0, 1.0);
    return at * std::max(0.0, size - static_cast<double>(visible_bytes_)) / size;
}

std::size_t EditorView::hit(const Style& style, const session::FileSession& file, float x,
                            float y) const {
    const Metrics& m = style.metrics;
    const auto& viewport = file.viewport();
    const auto& text = file.document().text();
    const double row_at = std::floor((y - text_.y) / m.line + viewport.hidden());
    std::vector<layout::Row> rows;
    viewport.visible(text, rows);
    if (rows.empty()) return 0;
    const auto index =
        static_cast<std::size_t>(std::clamp(row_at, 0.0, static_cast<double>(rows.size() - 1)));
    if (row_at < 0) return rows.front().begin;
    if (row_at >= static_cast<double>(rows.size()))
        return rows.back().ends_line ? rows.back().end : rows.back().begin;
    return layout::offset_at(text, rows[index],
                             viewport.left() + static_cast<double>(x - text_.x) / m.cell,
                             viewport.options());
}

} // namespace velox::view
