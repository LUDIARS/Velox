// Domain: settings
#include "velox/settings/command.h"

#include <algorithm>
#include <array>
#include <utility>

namespace velox::settings {
namespace {

// Command の並びと同じ順に置く。
constexpr std::array kCommands{
    CommandView{Command::NewFile, "file.new", "新しいファイル", "ctrl+n"},
    CommandView{Command::Open, "file.open", "ファイルを開く", "ctrl+o"},
    CommandView{Command::Save, "file.save", "保存", "ctrl+s"},
    CommandView{Command::SaveAs, "file.save_as", "名前を付けて保存", "ctrl+shift+s"},
    CommandView{Command::Close, "file.close", "閉じる", "ctrl+w"},
    CommandView{Command::Reload, "file.reload", "ディスクから読み直す", "f5"},
    CommandView{Command::Quit, "app.quit", "Velox を終わる", "ctrl+q"},
    CommandView{Command::NextTab, "tab.next", "次のタブ", "ctrl+tab"},
    CommandView{Command::PreviousTab, "tab.previous", "前のタブ", "ctrl+shift+tab"},
    CommandView{Command::Undo, "edit.undo", "取り消し", "ctrl+z"},
    CommandView{Command::Redo, "edit.redo", "やり直し", "ctrl+y"},
    CommandView{Command::Cut, "edit.cut", "切り取り", "ctrl+x"},
    CommandView{Command::Copy, "edit.copy", "コピー", "ctrl+c"},
    CommandView{Command::Paste, "edit.paste", "貼り付け", "ctrl+v"},
    CommandView{Command::SelectAll, "edit.select_all", "すべて選択", "ctrl+a"},
    CommandView{Command::DeleteLine, "edit.delete_line", "行を削除", "ctrl+shift+k"},
    CommandView{Command::DuplicateLine, "edit.duplicate_line", "行を複製", "ctrl+shift+d"},
    CommandView{Command::MoveLineUp, "edit.move_line_up", "行を上へ移動", "alt+up"},
    CommandView{Command::MoveLineDown, "edit.move_line_down", "行を下へ移動", "alt+down"},
    CommandView{Command::Indent, "edit.indent", "字下げを増やす", "ctrl+]"},
    CommandView{Command::Outdent, "edit.outdent", "字下げを減らす", "ctrl+["},
    CommandView{Command::Find, "find.open", "ファイルの中を探す", "ctrl+f"},
    CommandView{Command::Replace, "find.replace", "ファイルの中を置き換える", "ctrl+h"},
    CommandView{Command::FindNext, "find.next", "次の一致", "f3"},
    CommandView{Command::FindPrevious, "find.previous", "前の一致", "shift+f3"},
    CommandView{Command::FindCase, "find.match_case", "検索: 大文字と小文字を区別する", "alt+c"},
    CommandView{Command::FindWord, "find.whole_word", "検索: 単語の単位で探す", "alt+w"},
    CommandView{Command::FindRegex, "find.regex", "検索: 正規表現を使う", "alt+r"},
    CommandView{Command::SuggestPattern, "find.suggest", "検索: 正規表現の候補", "alt+/"},
    CommandView{Command::OpenFolder, "project.open", "フォルダーを開く", "ctrl+shift+o"},
    CommandView{Command::QuickOpen, "project.quick_open", "名前でファイルを開く", "ctrl+p"},
    CommandView{Command::FindInProject, "project.find", "プロジェクト全体から探す", "ctrl+shift+f"},
    CommandView{Command::OpenResult, "project.open_result", "検索の結果の場所を開く", "ctrl+enter"},
    CommandView{Command::NextResult, "project.next_result", "次の検索の結果", "f4"},
    CommandView{Command::PreviousResult, "project.previous_result", "前の検索の結果", "shift+f4"},
    CommandView{Command::GoToLine, "go.line", "行へ移動", "ctrl+g"},
    CommandView{Command::GoToDefinition, "go.definition", "定義へ移動", "f12"},
    CommandView{Command::FindReferences, "go.references", "使っている所を探す", "shift+f12"},
    CommandView{Command::ShowType, "go.type", "型と説明を見る (言語サーバー)", "alt+f12"},
    CommandView{Command::FindSymbol, "go.symbol", "名前で定義を探す", "ctrl+t"},
    CommandView{Command::FindSymbolInFile, "go.symbol_in_file", "このファイルの定義",
                "ctrl+shift+m"},
    CommandView{Command::GoBack, "go.back", "前にいた所へ戻る", "alt+left"},
    CommandView{Command::GoForward, "go.forward", "戻る前の所へ進む", "alt+right"},
    CommandView{Command::ProjectOverview, "project.overview", "プロジェクトの概要", ""},
    CommandView{Command::Preview, "view.preview", "Markdown のプレビュー", "ctrl+shift+v"},
    CommandView{Command::AiChat, "ai.chat", "AI に聞く (選択や検索の結果も渡せる)", "ctrl+l"},
    CommandView{Command::AiRewrite, "ai.rewrite", "選んだ所を AI に書き換えさせる", "ctrl+i"},
    CommandView{Command::AiPatterns, "ai.patterns", "言葉から正規表現を AI に作らせる", ""},
    CommandView{Command::AiExplainPattern, "ai.explain_pattern", "検索の正規表現を AI に説明させる",
                ""},
    CommandView{Command::AiComplete, "ai.complete", "ここに続くコードの候補を出す", "ctrl+space"},
    CommandView{Command::AiCompletion, "ai.toggle_completion", "入力中の候補を自動で出す・やめる",
                ""},
    CommandView{Command::AiAdopt, "ai.adopt", "AI の提案のこのまとまりを採用", ""},
    CommandView{Command::AiAdoptAll, "ai.adopt_all", "AI の提案をすべて採用", "ctrl+shift+enter"},
    CommandView{Command::AiStop, "ai.stop", "AI の答えを止める", ""},
    CommandView{Command::AiNewChat, "ai.new_chat", "AI との会話を新しく始める", ""},
    CommandView{Command::AiKey, "ai.key", "AI の API キーを入れる", ""},
    CommandView{Command::AiForgetKey, "ai.forget_key", "AI の API キーを消す", ""},
    CommandView{Command::AiProject, "ai.toggle_project", "このプロジェクトを AI に送らない・送る",
                ""},
    CommandView{Command::VoiceTalk, "voice.talk", "声で文字を入れる (押している間)", "f9"},
    CommandView{Command::VoiceOrder, "voice.order", "声で操作を頼む (押している間)", "shift+f9"},
    CommandView{Command::VoiceModel, "voice.model", "音声のモデルを選ぶ", ""},
    CommandView{Command::Palette, "app.palette", "コマンドの一覧", "ctrl+shift+p"},
    CommandView{Command::OpenSettings, "app.settings", "設定ファイルを開く", "ctrl+,"},
    CommandView{Command::ZoomIn, "view.zoom_in", "文字を大きくする", "ctrl+plus"},
    CommandView{Command::ZoomOut, "view.zoom_out", "文字を小さくする", "ctrl+-"},
    CommandView{Command::ZoomReset, "view.zoom_reset", "文字の大きさを戻す", "ctrl+0"},
    CommandView{Command::ThemeSystem, "view.theme_system", "テーマ: OS に合わせる", ""},
    CommandView{Command::ThemeLight, "view.theme_light", "テーマ: ライト", ""},
    CommandView{Command::ThemeDark, "view.theme_dark", "テーマ: ダーク", ""},
    CommandView{Command::ScreenStandard, "view.screen_standard", "画面: 標準", ""},
    CommandView{Command::ScreenClassic, "view.screen_classic", "画面: サクラエディタ風", ""},
    CommandView{Command::ScreenBare, "view.screen_bare", "画面: 本文だけ", ""},
    CommandView{Command::ChooseLook, "view.choose_look", "見た目を選ぶ (画面とテーマ)",
                "ctrl+shift+l"},
    CommandView{Command::Menu, "app.menu", "メニューを開く", "f10"},
    CommandView{Command::ToggleWrap, "view.wrap", "折り返しの切り替え", "alt+z"},
    CommandView{Command::ToggleRuler, "view.ruler", "ルーラーの切り替え", ""},
    CommandView{Command::ToggleLineNumbers, "view.line_numbers", "行番号の切り替え", ""},
    CommandView{Command::EncodingUtf8, "file.encoding_utf8", "文字コードを UTF-8 にする", ""},
    CommandView{Command::EncodingUtf8Bom, "file.encoding_utf8_bom",
                "文字コードを UTF-8 (BOM 付き) にする", ""},
    CommandView{Command::EncodingShiftJis, "file.encoding_shift_jis",
                "文字コードを Shift_JIS にする", ""},
    CommandView{Command::EncodingUtf16, "file.encoding_utf16", "文字コードを UTF-16 LE にする", ""},
    CommandView{Command::LineEndingLf, "file.line_ending_lf", "改行を LF にそろえる", ""},
    CommandView{Command::LineEndingCrLf, "file.line_ending_crlf", "改行を CRLF にそろえる", ""},
};
static_assert([] {
    for (std::size_t i = 0; i < kCommands.size(); ++i)
        if (std::to_underlying(kCommands[i].command) != i) return false;
    return true;
}());

} // namespace

std::span<const CommandView> commands() noexcept { return kCommands; }
const CommandView& info(Command command) noexcept { return kCommands[std::to_underlying(command)]; }

std::optional<Command> find_command(std::string_view id) noexcept {
    const auto found = std::ranges::find(kCommands, id, &CommandView::id);
    return found == kCommands.end() ? std::nullopt : std::optional(found->command);
}

} // namespace velox::settings
