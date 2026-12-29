// Domain: layout
#include "velox/layout/viewport.h"

#include <algorithm>
#include <cmath>

namespace velox::layout {

using text::Text;

void Viewport::resize(int columns, int rows) noexcept {
    options_.columns = std::max(columns, 1);
    rows_ = std::max(rows, 1);
}

void Viewport::set_wrap(bool wrap) noexcept {
    options_.wrap = wrap;
    left_ = 0;
}

Row Viewport::back(const Text& text, Row row, int count) const {
    while (count-- > 0) {
        const auto previous = previous_row(text, row, options_);
        if (!previous) break;
        row = *previous;
    }
    return row;
}

void Viewport::visible(const Text& text, std::vector<Row>& out) const {
    out.clear();
    std::optional<Row> row = row_at(text, top_, options_);
    for (int i = 0; i <= rows_ + 1 && row; ++i) {
        out.push_back(*row);
        row = next_row(text, *row, options_);
    }
}

void Viewport::scroll(const Text& text, double rows) {
    const double target = hidden_ + rows;
    auto steps = static_cast<int>(std::floor(target));
    hidden_ = target - steps;
    Row row = row_at(text, top_, options_);
    for (; steps > 0; --steps) {
        const auto next = next_row(text, row, options_);
        if (!next) {
            hidden_ = 0;
            break;
        }
        row = *next;
    }
    for (; steps < 0; ++steps) {
        const auto previous = previous_row(text, row, options_);
        if (!previous) {
            hidden_ = 0;
            break;
        }
        row = *previous;
    }
    if (!row.has_next) hidden_ = 0;
    top_ = row.begin;
}

void Viewport::scroll_columns(int columns) noexcept {
    if (!options_.wrap) left_ = std::max(0, left_ + columns);
}

void Viewport::reveal(const Text& text, std::size_t offset) {
    const Row wanted = row_at(text, offset, options_);
    if (wanted.begin <= top_) {
        // 上にはみ出した分だけ戻す。近くならその段を先頭に、遠くなら中ほどに。
        Row row = row_at(text, top_, options_);
        int distance = 0;
        while (row.begin > wanted.begin && distance < rows_) {
            row = back(text, row, 1);
            ++distance;
        }
        if (row.begin > wanted.begin) {
            center(text, offset);
        } else {
            top_ = wanted.begin;
            hidden_ = 0;
        }
    } else {
        // 見えている最後の段より下なら、その段が末尾に来るまで進める。
        std::optional<Row> row = row_at(text, top_, options_);
        int distance = 0;
        while (row && row->begin < wanted.begin && distance < rows_ * 2) {
            row = next_row(text, *row, options_);
            ++distance;
        }
        if (!row || row->begin < wanted.begin) {
            center(text, offset);
        } else if (distance >= rows_) {
            top_ = back(text, wanted, rows_ - 1).begin;
            hidden_ = 0;
        }
    }
    if (options_.wrap) return;
    const int column = column_of(text, wanted, offset, options_);
    constexpr int kMargin = 4;
    const int margin = std::min(kMargin, options_.columns / 4);
    if (column < left_ + margin) left_ = std::max(0, column - margin);
    if (column >= left_ + options_.columns - margin) left_ = column - options_.columns + margin + 1;
}

void Viewport::center(const Text& text, std::size_t offset) {
    top_ = back(text, row_at(text, offset, options_), rows_ / 2).begin;
    hidden_ = 0;
}

void Viewport::jump(const Text& text, double fraction) {
    const double at = std::clamp(fraction, 0.0, 1.0) * static_cast<double>(text.size());
    settle(text, std::min(static_cast<std::size_t>(at), text.size()));
}

void Viewport::settle(const Text& text, std::size_t top) {
    top_ = row_at(text, std::min(top, text.size()), options_).begin;
    hidden_ = 0;
}

} // namespace velox::layout
