// Domain: editing
#include "velox/editor/commands.h"

#include "velox/base/unicode.h"
#include "velox/editor/motion.h"

#include <algorithm>
#include <concepts>

namespace velox::editor {
namespace {

using text::Text;

/// 選択のある行の全体。end は最後の行の改行の後 (改行が無ければ本文の終わり)。
struct Lines {
    std::size_t begin = 0;
    std::size_t end = 0;
    bool terminated = false; // 最後の行が改行で終わっている
};

Lines selected_lines(const Document& document) {
    const Text& text = document.text();
    const Selection& selection = document.selection();
    std::size_t last = selection.end();
    // 行頭で終わる選択は、その行を含めない。
    if (!selection.empty() && last > selection.begin() && text.line_begin(last) == last) --last;
    const std::size_t newline = text.line_end(last);
    const bool terminated = newline < text.size();
    return {text.line_begin(selection.begin()), terminated ? newline + 1 : newline, terminated};
}

/// どの行も change で書き換え、選択を保ったまま 1 回の編集にする。
template <std::invocable<std::string_view, std::string&> Fn>
void rewrite_lines(Document& document, const Fn& change) {
    const Lines lines = selected_lines(document);
    const std::string before = document.text().slice(lines.begin, lines.end);
    const Selection old = document.selection();
    std::string after;
    after.reserve(before.size() + before.size() / 8);
    std::size_t anchor = old.anchor;
    std::size_t head = old.head;
    for (std::size_t at = 0; at < before.size() || (at == 0 && before.empty());) {
        const std::size_t newline = before.find('\n', at);
        const std::size_t next = newline == std::string::npos ? before.size() : newline + 1;
        const auto line = std::string_view(before).substr(at, next - at);
        const std::size_t written = after.size();
        const auto [removed, added] = change(line, after); // 行頭で消した長さと、足した長さ
        after.append(line.substr(removed));
        const auto move = [&](std::size_t position, std::size_t original) {
            const std::size_t line_at = lines.begin + at;
            if (original < line_at || original > lines.begin + next ||
                (original == lines.begin + next && next < before.size()))
                return position;
            const std::size_t inside = original - line_at;
            const std::size_t kept =
                inside > removed ? inside - removed + added : (inside == 0 ? 0 : added);
            return lines.begin + written + kept;
        };
        anchor = move(anchor, old.anchor);
        head = move(head, old.head);
        if (next == before.size()) break;
        at = next;
    }
    if (after == before) return;
    const std::size_t limit = lines.begin + after.size();
    document.edit(lines.begin, lines.end, after, EditKind::Other,
                  {std::min(anchor, limit), std::min(head, limit)});
}

std::string indentation(const Style& style) {
    return style.insert_spaces ? std::string(static_cast<std::size_t>(style.tab_width), ' ')
                               : std::string("\t");
}

bool several_lines(const Document& document) {
    const Selection& selection = document.selection();
    return document.text().find_newline(selection.begin(), selection.end()) != Text::npos;
}

} // namespace

std::string with_line_breaks(std::string_view text, std::string_view line_break) {
    std::string out;
    out.reserve(text.size());
    while (!text.empty()) {
        const std::size_t at = text.find_first_of("\r\n");
        out.append(text.substr(0, at));
        if (at == std::string_view::npos) break;
        out.append(line_break);
        text.remove_prefix(at + (text.substr(at).starts_with("\r\n") ? 2 : 1));
    }
    return out;
}

void type_text(Document& document, std::string_view text) {
    const Selection selection = document.selection();
    if (!selection.empty()) document.break_undo_group();
    document.edit(selection.begin(), selection.end(), text, EditKind::Typing);
}

void paste(Document& document, std::string_view text, const Style& style) {
    const Selection selection = document.selection();
    document.edit(selection.begin(), selection.end(), with_line_breaks(text, style.line_break));
}

void break_line(Document& document, const Style& style) {
    const Text& text = document.text();
    const Selection selection = document.selection();
    const std::size_t line = text.line_begin(selection.begin());
    const std::size_t indent_end = std::min(first_non_blank(text, line), selection.begin());
    std::string inserted(style.line_break);
    // 字下げだけで何万文字もある行は写さない。
    if (indent_end - line <= 4096) inserted += text.slice(line, indent_end);
    document.edit(selection.begin(), selection.end(), inserted, EditKind::Typing);
}

void erase(Document& document, bool forward, bool word) {
    const Text& text = document.text();
    Selection range = document.selection();
    if (range.empty()) {
        if (forward)
            range.head = word ? next_word(text, range.head) : next_character(text, range.head);
        else
            range.head =
                word ? previous_word(text, range.head) : previous_character(text, range.head);
    }
    const auto kind = word || !document.selection().empty() ? EditKind::Other
                      : forward                             ? EditKind::Delete
                                                            : EditKind::Backspace;
    document.edit(range.begin(), range.end(), {}, kind);
}

void insert_tab(Document& document, const Style& style) {
    if (several_lines(document)) {
        indent(document, style);
        return;
    }
    if (!style.insert_spaces) {
        type_text(document, "\t");
        return;
    }
    const Selection selection = document.selection();
    const std::string before =
        document.text().slice(document.text().line_begin(selection.begin()), selection.begin());
    int column = 0;
    for (std::string_view rest = before; !rest.empty();) {
        const auto decoded = base::decode_utf8(rest);
        rest.remove_prefix(decoded.length);
        column += decoded.value == U'\t' ? style.tab_width - column % style.tab_width
                                         : base::cell_width(decoded.value);
    }
    type_text(
        document,
        std::string(static_cast<std::size_t>(style.tab_width - column % style.tab_width), ' '));
}

void indent(Document& document, const Style& style) {
    const std::string unit = indentation(style);
    rewrite_lines(document, [&](std::string_view line, std::string& out) {
        const bool blank = line.find_first_not_of("\r\n") == std::string_view::npos;
        if (blank) return std::pair<std::size_t, std::size_t>{0, 0};
        out += unit;
        return std::pair<std::size_t, std::size_t>{0, unit.size()};
    });
}

void outdent(Document& document, const Style& style) {
    rewrite_lines(document, [&](std::string_view line, std::string&) {
        std::size_t removed = 0;
        if (line.starts_with('\t'))
            removed = 1;
        else
            while (removed < line.size() && removed < static_cast<std::size_t>(style.tab_width) &&
                   line[removed] == ' ')
                ++removed;
        return std::pair<std::size_t, std::size_t>{removed, 0};
    });
}

Clip copy(const Document& document) {
    const Selection& selection = document.selection();
    if (!selection.empty())
        return {document.text().slice(selection.begin(), selection.end()), false};
    const Lines lines = selected_lines(document);
    return {document.text().slice(lines.begin, lines.end), true};
}

void cut(Document& document) {
    const Selection selection = document.selection();
    if (selection.empty())
        delete_lines(document);
    else
        document.edit(selection.begin(), selection.end(), {});
}

void delete_lines(Document& document) {
    const Lines lines = selected_lines(document);
    const Text& text = document.text();
    std::size_t begin = lines.begin;
    // 最後の行には改行が無いので、前の行の改行ごと消す。
    if (!lines.terminated && begin > 0) {
        --begin;
        if (begin > 0 && text.slice(begin - 1, begin) == "\r") --begin;
    }
    document.edit(begin, lines.end, {}, EditKind::Other,
                  Selection::caret(lines.terminated ? lines.begin : text.line_begin(begin)));
}

void duplicate_lines(Document& document, const Style& style) {
    const Lines lines = selected_lines(document);
    std::string copy = document.text().slice(lines.begin, lines.end);
    const std::size_t shift = copy.size() + (lines.terminated ? 0 : style.line_break.size());
    copy = lines.terminated ? copy : std::string(style.line_break) + copy;
    const Selection old = document.selection();
    document.edit(lines.end, lines.end, copy, EditKind::Other,
                  {old.anchor + shift, old.head + shift});
}

void move_lines(Document& document, bool down, const Style& style) {
    const Text& text = document.text();
    const Lines lines = selected_lines(document);
    if (down ? !lines.terminated : lines.begin == 0) return;
    const std::size_t other_begin = down ? lines.end : text.line_begin(lines.begin - 1);
    const std::size_t other_newline = down ? text.line_end(other_begin) : lines.begin - 1;
    const std::size_t other_end = down ? std::min(other_newline + 1, text.size()) : lines.begin;
    if (down && other_begin == text.size()) return;
    std::string moved = text.slice(lines.begin, lines.end);
    std::string other = text.slice(other_begin, other_end);
    // 末尾の行には改行が無い。入れ替えた後も、末尾だけに改行が無い形を保つ。
    std::string& first = down ? other : moved;
    std::string& second = down ? moved : other;
    if (!first.ends_with('\n')) {
        first += style.line_break;
        second.resize(second.size() - (second.ends_with("\r\n") ? 2 : 1));
    }
    const Selection old = document.selection();
    const std::size_t begin = std::min(lines.begin, other_begin);
    const std::size_t target = down ? begin + other.size() : begin;
    const std::size_t limit = begin + first.size() + second.size();
    const auto place = [&](std::size_t at) { return std::min(at - lines.begin + target, limit); };
    document.edit(begin, std::max(lines.end, other_end), first + second, EditKind::Other,
                  {place(old.anchor), place(old.head)});
}

} // namespace velox::editor
