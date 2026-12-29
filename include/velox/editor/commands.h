// Domain: editing
// 選択に対する編集の操作。画面の行 (折り返し) には関わらない。
#pragma once
#include "velox/editor/document.h"

#include <string>
#include <string_view>

namespace velox::editor {

/// 打ち方の決まり。拡張子ごとの設定とファイルの改行から決まる。
struct Style {
    int tab_width = 4;
    bool insert_spaces = true;
    std::string line_break = "\n";
};

/// 選択を text に置き換える。打った文字と貼り付けた文字のどちらにも使う。
void type_text(Document& document, std::string_view text);
/// 貼り付け。改行をこのファイルの改行にそろえる。
void paste(Document& document, std::string_view text, const Style& style);
/// 改行し、前の行の字下げを引き継ぐ。
void break_line(Document& document, const Style& style);
/// 選択か、その前 (forward なら後) の 1 文字を消す。word なら単語ごと。
void erase(Document& document, bool forward, bool word);
/// 選択が 1 行に収まれば次のタブ位置まで空白を入れ、複数行ならどの行も字下げする。
void insert_tab(Document& document, const Style& style);
void indent(Document& document, const Style& style);
void outdent(Document& document, const Style& style);

/// 選択、または選択が無ければカーソルのある行 (改行を含む)。コピーと切り取りの対象。
struct Clip {
    std::string text;
    bool whole_line = false;
};
[[nodiscard]] Clip copy(const Document& document);
void cut(Document& document);

void delete_lines(Document& document);
void duplicate_lines(Document& document, const Style& style);
/// 選択のある行を 1 行だけ上 (down なら下) へ動かす。
void move_lines(Document& document, bool down, const Style& style);

/// どの改行も line_break にそろえた写し。
[[nodiscard]] std::string with_line_breaks(std::string_view text, std::string_view line_break);

} // namespace velox::editor
