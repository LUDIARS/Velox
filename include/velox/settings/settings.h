// Domain: settings
// 利用者の設定。TOML のファイル 1 つから読み、書き換えたらその場で読み直して反映する。
#pragma once
#include "velox/settings/keymap.h"
#include "velox/settings/screen.h"
#include "velox/settings/theme.h"
#include "velox/syntax/lexer.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace velox::settings {

enum class Appearance : std::uint8_t { System, Light, Dark };

/// 拡張子ごとの設定。
struct Language {
    std::string name;
    std::vector<std::string> extensions; // 点は付けない。小文字
    int tab_width = 4;
    bool insert_spaces = true;
    syntax::LexerRules rules;        // 色付けの決まり
    std::vector<std::string> server; // 言語サーバーの起動のしかた。空なら使わない
};

/// AI の問い合わせ先。鍵はここには書かない。
struct Ai {
    enum class Provider : std::uint8_t { Claude, OpenAi };
    enum class Effort : std::uint8_t { Low, Medium, High };
    Provider provider = Provider::Claude;
    std::string url;              // 空なら、それぞれの既定
    std::string model;            // 指示と会話に使う。空なら既定
    std::string completion_model; // 入力中の候補に使う軽いもの。空なら既定
    Effort effort = Effort::Medium;
};

/// 音声入力。認識はこのコンピューターの中で行う。
struct Voice {
    std::string model; // whisper.cpp のモデルのファイル。空なら、画面で選んだもの
    std::string language = "ja"; // "auto" なら聞き分ける
    bool symbols = true;         // コードの中では「かっこ」などを記号に直す
    std::vector<std::pair<std::string, std::string>> words; // 話した言葉と、入れる文字
};

struct Settings {
    std::vector<std::string> fonts;          // 前から順に探す。空なら OS の既定
    std::vector<std::string> fallback_fonts; // 上のフォントに無い文字を補う
    float font_size = 14;                    // 96 DPI での px
    float line_height = 1.5F;                // 文字の大きさに対する倍率
    Appearance appearance = Appearance::System;
    Screen screen = Screen::Standard;
    struct Colors {
        Theme light, dark;
    };
    std::array<Colors, kScreenCount> colors; // 画面のパターンごと
    bool line_numbers = true;
    bool relative_line_numbers = false; // カーソルのある行からの差を出す
    bool show_ruler = true;
    std::vector<int> rulers{80, 100, 120}; // 縦線を引く桁
    bool wrap = false;
    int scroll_lines = 3;            // ホイール 1 目盛りで動く行数
    std::vector<Language> languages; // 前にあるものが優先
    Keymap keys = Keymap::defaults();
    Ai ai;
    Voice voice;

    [[nodiscard]] const Language& language_for(const std::filesystem::path& path) const;
    [[nodiscard]] bool dark(bool system_dark) const noexcept;
    [[nodiscard]] const Theme& theme(bool system_dark) const noexcept;
};

inline constexpr float kMinFontSize = 6;
inline constexpr float kMaxFontSize = 72;

/// 読めた設定と、使えなかった所の説明。使えない所は既定のままにする。
struct Loaded {
    Settings settings;
    std::vector<std::string> problems;
};
[[nodiscard]] Settings defaults();
[[nodiscard]] Loaded parse(std::string_view toml);
/// 書き換えて使えるように、既定値と説明を並べた設定ファイルの中身。
[[nodiscard]] std::string_view default_file() noexcept;

/// この利用者の設定ファイルの場所。
[[nodiscard]] std::filesystem::path settings_path();

} // namespace velox::settings
