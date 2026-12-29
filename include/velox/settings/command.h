// Domain: settings
// エディタに頼める操作の一覧。ショートカット、コマンドの一覧、設定ファイルのどれもこの表を使う。
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace velox::settings {

enum class Command : std::uint8_t {
    NewFile,
    Open,
    Save,
    SaveAs,
    Close,
    Reload,
    Quit,
    NextTab,
    PreviousTab,
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    SelectAll,
    DeleteLine,
    DuplicateLine,
    MoveLineUp,
    MoveLineDown,
    Indent,
    Outdent,
    Find,
    Replace,
    FindNext,
    FindPrevious,
    FindCase,
    FindWord,
    FindRegex,
    SuggestPattern,
    OpenFolder,
    QuickOpen,
    FindInProject,
    OpenResult,
    NextResult,
    PreviousResult,
    GoToLine,
    GoToDefinition,
    FindReferences,
    ShowType,
    FindSymbol,
    FindSymbolInFile,
    GoBack,
    GoForward,
    ProjectOverview,
    Preview,
    AiChat,
    AiRewrite,
    AiPatterns,
    AiExplainPattern,
    AiComplete,
    AiCompletion,
    AiAdopt,
    AiAdoptAll,
    AiStop,
    AiNewChat,
    AiKey,
    AiForgetKey,
    AiProject,
    VoiceTalk,
    VoiceOrder,
    VoiceModel,
    Palette,
    OpenSettings,
    ZoomIn,
    ZoomOut,
    ZoomReset,
    ThemeSystem,
    ThemeLight,
    ThemeDark,
    ScreenStandard,
    ScreenClassic,
    ScreenBare,
    ChooseLook,
    Menu,
    ToggleWrap,
    ToggleRuler,
    ToggleLineNumbers,
    EncodingUtf8,
    EncodingUtf8Bom,
    EncodingShiftJis,
    EncodingUtf16,
    LineEndingLf,
    LineEndingCrLf,
};

struct CommandView {
    Command command;
    std::string_view id;    // 設定ファイルで使う名前
    std::string_view title; // 画面に出す名前
    std::string_view keys;  // 既定のショートカット。無ければ空
};
[[nodiscard]] std::span<const CommandView> commands() noexcept;
[[nodiscard]] const CommandView& info(Command command) noexcept;
[[nodiscard]] std::optional<Command> find_command(std::string_view id) noexcept;

} // namespace velox::settings
