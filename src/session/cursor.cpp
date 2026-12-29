// Domain: session
#include "velox/session/cursor.h"

#include "velox/editor/motion.h"

#include <algorithm>

namespace velox::session {

std::size_t Cursor::vertical(FileSession& file, std::size_t from, int rows) {
    const auto& text = file.document().text();
    const auto& options = file.viewport().options();
    layout::Row row = layout::row_at(text, from, options);
    if (column_ < 0) column_ = layout::column_of(text, row, from, options);
    const auto step = rows < 0 ? layout::previous_row : layout::next_row;
    int moved = 0;
    for (; moved < std::abs(rows); ++moved) {
        const auto next = step(text, row, options);
        if (!next) break;
        row = *next;
    }
    // これ以上動けなければ、本文の端まで動かす。
    if (moved == 0) return rows < 0 ? 0 : text.size();
    return layout::offset_at(text, row, column_, options);
}

void Cursor::move(FileSession& file, Motion motion, bool extend) {
    auto& document = file.document();
    const auto& text = document.text();
    const auto selection = document.selection();
    const auto& options = file.viewport().options();
    std::size_t head = selection.head;
    const bool up_or_down = motion == Motion::Up || motion == Motion::Down ||
                            motion == Motion::PageUp || motion == Motion::PageDown;
    if (!up_or_down) forget_column();
    const int page = std::max(1, file.viewport().row_count() - 1);
    switch (motion) {
        case Motion::Left:
            head = !extend && !selection.empty() ? selection.begin()
                                                 : editor::previous_character(text, head);
            break;
        case Motion::Right:
            head = !extend && !selection.empty() ? selection.end()
                                                 : editor::next_character(text, head);
            break;
        case Motion::WordLeft: head = editor::previous_word(text, head); break;
        case Motion::WordRight: head = editor::next_word(text, head); break;
        case Motion::Up: head = vertical(file, head, -1); break;
        case Motion::Down: head = vertical(file, head, 1); break;
        case Motion::PageUp:
        case Motion::PageDown: {
            const int rows = motion == Motion::PageUp ? -page : page;
            head = vertical(file, head, rows);
            file.viewport().scroll(text, rows);
            break;
        }
        case Motion::LineStart: {
            const auto row = layout::row_at(text, head, options);
            const std::size_t inner =
                row.starts_line ? std::min(editor::first_non_blank(text, row.begin), row.end)
                                : row.begin;
            head = head == inner ? row.begin : inner;
            break;
        }
        case Motion::LineEnd: {
            const auto row = layout::row_at(text, head, options);
            head = row.ends_line ? editor::line_content_end(text, head)
                                 : editor::previous_character(text, row.end);
            break;
        }
        case Motion::TextStart: head = 0; break;
        case Motion::TextEnd: head = text.size(); break;
    }
    document.select({extend ? selection.anchor : head, head});
    file.viewport().reveal(text, head);
}

} // namespace velox::session
