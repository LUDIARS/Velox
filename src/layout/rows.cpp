// Domain: layout
#include "velox/layout/rows.h"

#include "velox/base/unicode.h"

#include <algorithm>
#include <concepts>
#include <string>

namespace velox::layout {
namespace {

using text::Text;

int cells_of(char32_t value, int column, int tab_width) noexcept {
    if (value == U'\t') return tab_width - column % tab_width;
    return base::cell_width(value);
}

/// 段の文字を順に渡す。fn が false を返したら止める。
template <std::predicate<const Glyph&> Fn>
void walk(std::string_view bytes, int tab_width, const Fn& fn) {
    Glyph glyph;
    std::size_t at = 0;
    while (at < bytes.size()) {
        const auto decoded = base::decode_utf8(bytes.substr(at));
        glyph.value = decoded.value;
        glyph.offset = static_cast<std::uint32_t>(at);
        glyph.length = decoded.length;
        glyph.cells = cells_of(decoded.value, glyph.column, tab_width);
        if (!fn(glyph)) return;
        glyph.column += glyph.cells;
        at += decoded.length;
    }
}

/// 折り返す行の、begin から始まる段の終わり。空白の後か、全角文字の境目で切る。
std::size_t wrap_end(std::string_view bytes, const Options& options) {
    std::size_t cut = bytes.size();
    std::size_t good = 0;
    char32_t previous = 0;
    walk(bytes, options.tab_width, [&](const Glyph& glyph) {
        const bool wide = glyph.cells == 2 || base::cell_width(previous) == 2;
        if (glyph.offset > 0 && glyph.cells > 0 && (previous == U' ' || previous == U'\t' || wide))
            good = glyph.offset;
        if (glyph.column + glyph.cells > options.columns && glyph.offset > 0 && glyph.cells > 0 &&
            glyph.value != U' ') {
            cut = good > 0 ? good : glyph.offset;
            return false;
        }
        previous = glyph.value;
        return true;
    });
    return cut;
}

/// 本文の 1 行。
struct Line {
    std::size_t begin = 0;
    std::size_t content_end = 0; // CR と LF の前
    std::size_t next = 0;
    bool has_next = false;
    bool is_long = false; // 巨大な行。content_end などは決まっていない
};

Line line_from(const Text& text, std::size_t begin) {
    Line line{.begin = begin};
    const std::size_t limit = begin + kLongLine + 2;
    const std::size_t newline = text.find_newline(begin, limit);
    if (newline == Text::npos && limit < text.size()) {
        line.is_long = true;
        return line;
    }
    line.has_next = newline != Text::npos;
    line.content_end = line.has_next ? newline : text.size();
    line.next = line.content_end + 1;
    if (line.has_next && line.content_end > begin &&
        text.chunk_before(line.content_end).back() == '\r')
        --line.content_end;
    line.is_long = line.content_end - begin > kLongLine;
    return line;
}

std::size_t long_step(const Options& options) noexcept {
    return static_cast<std::size_t>(std::max(options.columns, 16));
}

/// 巨大な行の、先頭から数えて index 番目の段の始まり。文字の途中なら次の文字まで進める。
std::size_t long_boundary(const Text& text, std::size_t line_begin, std::size_t index,
                          const Options& options) {
    std::size_t at = line_begin + index * long_step(options);
    if (index == 0 || at >= text.size()) return std::min(at, text.size());
    std::string scratch;
    const auto near = text.view(at, std::min(at + 3, text.size()), scratch);
    for (const char byte : near) {
        if ((static_cast<unsigned char>(byte) & 0xC0) != 0x80) break;
        ++at;
    }
    return at;
}

bool at_line_end(const Text& text, std::size_t at) {
    std::string scratch;
    const auto near = text.view(at, std::min(at + 2, text.size()), scratch);
    return near.empty() || near[0] == '\n' || near == "\r\n";
}

Row long_row(const Text& text, std::size_t line_begin, std::size_t offset, const Options& options) {
    std::size_t index = (offset - line_begin) / long_step(options);
    // 文字の途中を避けて進めた境目が offset を越えたときと、行末だけの空の段になるときは、1
    // つ前の段に入れる。
    while (index > 0) {
        const std::size_t begin = long_boundary(text, line_begin, index, options);
        if (begin <= offset && !at_line_end(text, begin)) break;
        --index;
    }
    Row row;
    row.begin = long_boundary(text, line_begin, index, options);
    row.starts_line = index == 0;
    const std::size_t limit = long_boundary(text, line_begin, index + 1, options);
    if (!at_line_end(text, limit)) {
        const std::size_t newline = text.find_newline(row.begin, limit);
        if (newline == Text::npos) {
            row.end = row.next = limit;
            row.has_next = true;
            row.ends_line = false;
            return row;
        }
    }
    const std::size_t newline = text.find_newline(row.begin, limit + 2);
    row.has_next = newline != Text::npos;
    row.end = row.has_next ? newline : text.size();
    row.next = row.end + 1;
    if (row.has_next && row.end > row.begin && text.chunk_before(row.end).back() == '\r') --row.end;
    return row;
}

Row short_row(const Text& text, const Line& line, std::size_t offset, const Options& options) {
    Row row{
        .begin = line.begin, .end = line.content_end, .next = line.next, .has_next = line.has_next};
    if (!options.wrap) return row;
    std::string scratch;
    auto left = text.view(line.begin, line.content_end, scratch);
    while (true) {
        const std::size_t cut = wrap_end(left, options);
        if (cut >= left.size()) return row;
        const std::size_t boundary = row.begin + cut;
        if (offset < boundary) {
            row.end = row.next = boundary;
            row.has_next = true;
            row.ends_line = false;
            return row;
        }
        row.begin = boundary;
        row.starts_line = false;
        left.remove_prefix(cut);
    }
}

} // namespace

Row row_at(const Text& text, std::size_t offset, const Options& options) {
    const Line line = line_from(text, text.line_begin(offset));
    return line.is_long ? long_row(text, line.begin, offset, options)
                        : short_row(text, line, offset, options);
}

std::optional<Row> next_row(const Text& text, const Row& row, const Options& options) {
    if (!row.has_next) return std::nullopt;
    if (!row.ends_line) return row_at(text, row.next, options);
    const Line line = line_from(text, row.next);
    return line.is_long ? long_row(text, line.begin, line.begin, options)
                        : short_row(text, line, line.begin, options);
}

std::optional<Row> previous_row(const Text& text, const Row& row, const Options& options) {
    if (row.begin == 0) return std::nullopt;
    return row_at(text, row.begin - 1, options);
}

void shape(const Text& text, const Row& row, const Options& options, int first_column,
           int last_column, std::vector<Glyph>& out) {
    out.clear();
    std::string scratch;
    walk(text.view(row.begin, row.end, scratch), options.tab_width, [&](const Glyph& glyph) {
        if (glyph.column >= last_column) return false;
        if (glyph.column + std::max(glyph.cells, 1) > first_column) out.push_back(glyph);
        return true;
    });
}

int column_of(const Text& text, const Row& row, std::size_t offset, const Options& options) {
    std::string scratch;
    int column = 0;
    walk(text.view(row.begin, std::min(offset, row.end), scratch), options.tab_width,
         [&column](const Glyph& glyph) {
             column = glyph.column + glyph.cells;
             return true;
         });
    return column;
}

std::size_t offset_at(const Text& text, const Row& row, double column, const Options& options) {
    std::string scratch;
    std::size_t found = row.end;
    walk(text.view(row.begin, row.end, scratch), options.tab_width, [&](const Glyph& glyph) {
        // 文字の前半を指せばその前、後半を指せばその次。
        if (glyph.cells == 0 || glyph.column + glyph.cells / 2.0 <= column) return true;
        found = row.begin + glyph.offset;
        return false;
    });
    // 折り返しで切れた段の終わりは次の段の先頭と同じ位置なので、1 文字手前に置く。
    if (found == row.end && !row.ends_line && row.end > row.begin) {
        const auto bytes = text.view(row.begin, row.end, scratch);
        std::size_t last = bytes.size() - 1;
        last = base::floor_boundary(bytes, last);
        return row.begin + last;
    }
    return found;
}

} // namespace velox::layout
