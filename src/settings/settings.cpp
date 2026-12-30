// Domain: settings
#include "velox/settings/settings.h"

#include "velox/base/wide.h"
#include "velox/syntax/language.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>
#include <utility>

#define TOML_EXCEPTIONS 0
#include <toml++/toml.hpp>

namespace velox::settings {
namespace {

const Language kPlain{.name = "テキスト",
                      .extensions = {},
                      .tab_width = 4,
                      .insert_spaces = true,
                      .rules = syntax::known_rules({}),
                      .server = {}};

std::vector<Language> default_languages() {
    std::vector<Language> languages{
        {"C++",
         {"cpp", "cc", "cxx", "c", "h", "hh", "hpp", "hxx", "inl", "ipp", "ixx", "cppm"},
         4,
         true,
         {},
         {}},
        {"GLSL", {"glsl", "vert", "frag", "comp", "geom", "hlsl"}, 4, true, {}, {}},
        {"CMake", {"cmake"}, 2, true, {}, {}},
        {"Python", {"py"}, 4, true, {}, {}},
        {"Rust", {"rs"}, 4, true, {}, {}},
        {"TypeScript", {"ts", "tsx", "js", "jsx", "mjs"}, 2, true, {}, {}},
        {"JSON", {"json", "jsonc"}, 2, true, {}, {}},
        {"TOML", {"toml"}, 2, true, {}, {}},
        {"YAML", {"yml", "yaml"}, 2, true, {}, {}},
        {"Markdown", {"md", "markdown"}, 2, true, {}, {}},
        {"Makefile", {"mk", "makefile"}, 4, false, {}, {}},
        {"Go", {"go"}, 4, false, {}, {}},
    };
    for (auto& language : languages) language.rules = syntax::known_rules(language.name);
    // rust-analyzer などは、開いただけでプロジェクトの中のコードを動かすので、既定では使わない。
    languages.front().server = {"clangd"};
    return languages;
}

std::string lower(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

/// 1 つの表を読む。型や範囲が合わないものは problems に書いて、前の値を残す。
class Reader {
public:
    Reader(const toml::table& table, std::string prefix, std::vector<std::string>& problems)
        : table_(table), prefix_(std::move(prefix)), problems_(problems) {}

    void read(std::string_view key, bool& out) const {
        if (const auto* node = find(key)) {
            if (const auto value = node->value<bool>())
                out = *value;
            else
                complain(key, "true か false で書きます");
        }
    }
    template <typename T>
    void read(std::string_view key, T& out, T low, T high) const {
        const auto* const node = find(key);
        if (node == nullptr) return;
        const auto value = node->value<double>();
        if (value && *value >= static_cast<double>(low) && *value <= static_cast<double>(high))
            out = static_cast<T>(*value);
        else
            complain(key, std::to_string(static_cast<int>(low)) + " から " +
                              std::to_string(static_cast<int>(high)) + " の数で書きます");
    }
    void read(std::string_view key, std::vector<std::string>& out) const {
        const auto* const node = find(key);
        if (node == nullptr) return;
        if (const auto one = node->value<std::string>()) {
            out = {*one};
            return;
        }
        const auto* const list = node->as_array();
        std::vector<std::string> values;
        if (list != nullptr)
            for (const auto& item : *list)
                if (const auto value = item.value<std::string>()) values.push_back(*value);
        if (list == nullptr || values.size() != list->size())
            complain(key, "文字列か、文字列の並びで書きます");
        else
            out = std::move(values);
    }
    void read(std::string_view key, std::vector<int>& out) const {
        const auto* const node = find(key);
        if (node == nullptr) return;
        const auto* const list = node->as_array();
        std::vector<int> values;
        if (list != nullptr)
            for (const auto& item : *list)
                if (const auto value = item.value<int>(); value && *value > 0 && *value <= 1000)
                    values.push_back(*value);
        if (list == nullptr || values.size() != list->size())
            complain(key, "1 から 1000 の数の並びで書きます");
        else
            out = std::move(values);
    }
    /// 始まりと終わりの組の並び。
    void read(std::string_view key, std::vector<std::pair<std::string, std::string>>& out) const {
        const auto* const node = find(key);
        if (node == nullptr) return;
        const auto* const list = node->as_array();
        std::vector<std::pair<std::string, std::string>> values;
        if (list != nullptr)
            for (const auto& item : *list)
                if (const auto* const pair = item.as_array();
                    pair != nullptr && pair->size() == 2) {
                    auto open = pair->get(0)->value<std::string>();
                    auto close = pair->get(1)->value<std::string>();
                    if (open && close && !open->empty() && !close->empty())
                        values.emplace_back(std::move(*open), std::move(*close));
                }
        if (list == nullptr || values.size() != list->size() || values.size() > 100)
            complain(key, "[[\"始まり\", \"終わり\"]] の形で書きます");
        else
            out = std::move(values);
    }
    [[nodiscard]] std::optional<std::string> text(std::string_view key) const {
        const auto* const node = find(key);
        if (node == nullptr) return std::nullopt;
        auto value = node->value<std::string>();
        if (!value) complain(key, "文字列で書きます");
        return value;
    }
    void complain(std::string_view key, std::string_view reason) const {
        problems_.push_back(prefix_ + std::string(key) + ": " + std::string(reason));
    }

private:
    [[nodiscard]] const toml::node* find(std::string_view key) const { return table_.get(key); }

    const toml::table& table_;
    std::string prefix_;
    std::vector<std::string>& problems_;
};

void read_theme(const toml::table& root, std::string_view name, Theme& theme,
                std::vector<std::string>& problems) {
    const auto* const table = root["theme"][name].as_table();
    if (table == nullptr) return;
    const Reader reader(*table, "theme." + std::string(name) + ".", problems);
    for (const auto& entry : theme_entries())
        if (const auto text = reader.text(entry.name)) {
            if (const auto color = parse_color(*text))
                theme.*entry.color = *color;
            else
                reader.complain(entry.name, to_string(color.error()));
        }
}

/// 色付けの決まりのうち、書いてあるものだけを替える。
void read_rules(const Reader& reader, syntax::LexerRules& rules) {
    reader.read("line_comments", rules.line_comments);
    reader.read("block_comments", rules.block_comments);
    reader.read("long_strings", rules.long_strings);
    if (const auto quotes = reader.text("quotes")) rules.quotes = *quotes;
    reader.read("raw_strings", rules.raw_strings);
    reader.read("preprocessor", rules.preprocessor);
    reader.read("uppercase_types", rules.uppercase_types);
    reader.read("keywords", rules.keywords);
    reader.read("types", rules.types);
    reader.read("constants", rules.constants);
    rules = syntax::prepared(std::move(rules));
}

void read_languages(const toml::table& root, std::vector<Language>& languages,
                    std::vector<std::string>& problems) {
    const auto* const list = root["language"].as_array();
    if (list == nullptr) return;
    std::vector<Language> added;
    for (const auto& node : *list) {
        const auto* const table = node.as_table();
        if (table == nullptr) continue;
        const Reader reader(*table, "language.", problems);
        const auto name = reader.text("name");
        if (!name) {
            reader.complain("name", "言語の名前が要ります");
            continue;
        }
        const auto known = std::ranges::find(languages, *name, &Language::name);
        Language language = known != languages.end() ? *known
                                                     : Language{.name = *name,
                                                                .extensions = {},
                                                                .tab_width = 4,
                                                                .insert_spaces = true,
                                                                .rules = syntax::known_rules({}),
                                                                .server = {}};
        reader.read("extensions", language.extensions);
        for (auto& extension : language.extensions)
            extension = lower(extension.starts_with('.') ? extension.substr(1) : extension);
        reader.read("tab_width", language.tab_width, 1, 16);
        reader.read("insert_spaces", language.insert_spaces);
        read_rules(reader, language.rules);
        reader.read("server", language.server);
        added.push_back(std::move(language));
    }
    languages.insert(languages.begin(), added.begin(), added.end());
}

void read_keys(const toml::table& root, Keymap& keys, std::vector<std::string>& problems) {
    const auto* const table = root["keys"].as_table();
    if (table == nullptr) return;
    for (const auto& [key, node] : *table) {
        const auto chord = parse_chord(key.str());
        const auto id = node.value<std::string>();
        const auto command = id ? find_command(*id) : std::nullopt;
        if (!chord)
            problems.push_back("keys." + std::string(key.str()) + ": キーの書き方が読めません");
        else if (!id || (!command && !id->empty()))
            problems.push_back("keys." + std::string(key.str()) + ": その名前の操作はありません");
        else
            keys.assign(*chord, command);
    }
}

void read_ai(const toml::table& root, Ai& ai, std::vector<std::string>& problems) {
    const auto* const table = root["ai"].as_table();
    if (table == nullptr) return;
    const Reader reader(*table, "ai.", problems);
    if (const auto provider = reader.text("provider")) {
        if (*provider == "claude")
            ai.provider = Ai::Provider::Claude;
        else if (*provider == "openai")
            ai.provider = Ai::Provider::OpenAi;
        else
            reader.complain("provider", "claude か openai (OpenAI 互換の API) で書きます");
    }
    if (const auto effort = reader.text("effort")) {
        if (*effort == "low")
            ai.effort = Ai::Effort::Low;
        else if (*effort == "medium")
            ai.effort = Ai::Effort::Medium;
        else if (*effort == "high")
            ai.effort = Ai::Effort::High;
        else
            reader.complain("effort", "low、medium、high のどれかで書きます");
    }
    if (const auto url = reader.text("url")) ai.url = *url;
    while (ai.url.ends_with('/')) ai.url.pop_back();
    if (const auto model = reader.text("model")) ai.model = *model;
    if (const auto model = reader.text("completion_model")) ai.completion_model = *model;
    if (table->contains("key") || table->contains("api_key"))
        problems.emplace_back(
            "ai.key: 鍵は設定に書かず、「AI の API キーを入れる」で入れてください");
}

void read_voice(const toml::table& root, Voice& voice, std::vector<std::string>& problems) {
    const auto* const table = root["voice"].as_table();
    if (table == nullptr) return;
    const Reader reader(*table, "voice.", problems);
    if (const auto model = reader.text("model")) voice.model = *model;
    if (const auto language = reader.text("language")) voice.language = *language;
    reader.read("symbols", voice.symbols);
    const auto* const words = (*table)["words"].as_table();
    if (words == nullptr) return;
    for (const auto& [said, node] : *words) {
        if (const auto typed = node.value<std::string>())
            voice.words.emplace_back(said.str(), *typed);
        else
            problems.push_back("voice.words." + std::string(said.str()) + ": 文字列で書きます");
    }
}

} // namespace

const Language& Settings::language_for(const std::filesystem::path& path) const {
    const std::string name = lower(base::path_to_utf8(path.filename()));
    const std::string extension = lower(base::path_to_utf8(path.extension()));
    for (const auto& language : languages)
        for (const auto& candidate : language.extensions)
            if (name == candidate ||
                (extension.size() > 1 && candidate == std::string_view(extension).substr(1)))
                return language;
    if (name == "cmakelists.txt")
        if (const auto cmake = std::ranges::find(languages, "CMake", &Language::name);
            cmake != languages.end())
            return *cmake;
    return kPlain;
}

bool Settings::dark(bool system_dark) const noexcept {
    return appearance == Appearance::Dark || (appearance == Appearance::System && system_dark);
}

const Theme& Settings::theme(bool system_dark) const noexcept {
    const auto& pair = colors[std::to_underlying(screen)];
    return dark(system_dark) ? pair.dark : pair.light;
}

Settings defaults() {
    Settings settings;
    settings.languages = default_languages();
    for (const auto& view : screens())
        settings.colors[std::to_underlying(view.screen)] = {view.light(), view.dark()};
    return settings;
}

Loaded parse(std::string_view source) {
    Loaded out{.settings = defaults(), .problems = {}};
    const auto result = toml::parse(source);
    if (!result) {
        std::ostringstream message;
        message << result.error().source().begin.line
                << " 行目が読めません: " << result.error().description();
        out.problems.push_back(message.str());
        return out;
    }
    const toml::table& root = result.table();
    Settings& settings = out.settings;
    if (const auto* const table = root["editor"].as_table()) {
        const Reader reader(*table, "editor.", out.problems);
        reader.read("font", settings.fonts);
        reader.read("fallback_font", settings.fallback_fonts);
        reader.read("font_size", settings.font_size, kMinFontSize, kMaxFontSize);
        reader.read("line_height", settings.line_height, 1.0F, 3.0F);
        reader.read("line_numbers", settings.line_numbers);
        reader.read("relative_line_numbers", settings.relative_line_numbers);
        reader.read("show_ruler", settings.show_ruler);
        reader.read("rulers", settings.rulers);
        reader.read("wrap", settings.wrap);
        reader.read("scroll_lines", settings.scroll_lines, 1, 50);
    }
    if (const auto* const table = root["window"].as_table()) {
        const Reader reader(*table, "window.", out.problems);
        if (const auto name = reader.text("screen")) {
            if (const auto screen = find_screen(*name))
                settings.screen = *screen;
            else
                reader.complain("screen", "standard、classic、bare のどれかで書きます");
        }
    }
    if (const auto* const table = root["theme"].as_table()) {
        const Reader reader(*table, "theme.", out.problems);
        if (const auto mode = reader.text("mode")) {
            if (*mode == "system")
                settings.appearance = Appearance::System;
            else if (*mode == "light")
                settings.appearance = Appearance::Light;
            else if (*mode == "dark")
                settings.appearance = Appearance::Dark;
            else
                reader.complain("mode", "system、light、dark のどれかで書きます");
        }
        // 書いた色は、どの画面のパターンにも使う。使えない所の説明は 1 回だけ出す。
        for (std::vector<std::string> repeated; auto& pair : settings.colors) {
            auto& problems = &pair == &settings.colors.front() ? out.problems : repeated;
            read_theme(root, "light", pair.light, problems);
            read_theme(root, "dark", pair.dark, problems);
        }
    }
    read_languages(root, settings.languages, out.problems);
    read_keys(root, settings.keys, out.problems);
    read_ai(root, settings.ai, out.problems);
    read_voice(root, settings.voice, out.problems);
    return out;
}

std::string_view default_file() noexcept {
    return R"(# Velox の設定。保存すると、その場で反映されます。

[editor]
# font = ["Cascadia Mono", "BIZ UDGothic"]   # 前から順に探す
# fallback_font = ["Yu Gothic", "Segoe UI Emoji"]
font_size = 14
line_height = 1.5
line_numbers = true
relative_line_numbers = false
show_ruler = true
rulers = [80, 100, 120]
wrap = false
scroll_lines = 3

[window]
screen = "standard"   # standard (標準)、classic (サクラエディタ風)、bare (本文だけ)

[theme]
mode = "system"   # system、light、dark

# 色を変えるとき。名前は README の「設定」にあります。
# [theme.dark]
# background = "#181B20"

# 拡張子ごとの設定。
# [[language]]
# name = "C++"
# extensions = ["cpp", "h", "hpp"]
# tab_width = 4
# insert_spaces = true
# 言語サーバー。C++ では、PATH に clangd があり、プロジェクトに compile_commands.json があれば
# 使います。使わないときは [] にします。
# server = ["clangd", "--compile-commands-dir=build/verify"]
# 知らない言語にも、決まりを書けば色が付きます。
# [[language]]
# name = "Lua"
# extensions = ["lua"]
# line_comments = ["--"]
# block_comments = [["--[[", "]]"]]
# keywords = ["and", "do", "else", "end", "for", "function", "if", "local", "return", "then"]
# constants = ["true", "false", "nil"]

# AI。鍵は、操作の一覧の「AI の API キーを入れる」から入れます。ここには書きません。
# [ai]
# provider = "claude"            # claude か openai (llama.cpp や Ollama など OpenAI 互換の API)
# model = "claude-opus-5-6"
# completion_model = "claude-haiku-5-5"   # 入力中の候補に使う軽いモデル
# effort = "medium"              # low、medium、high
# ローカルのモデルを使うとき:
# provider = "openai"
# url = "http://localhost:11434/v1"
# model = "qwen3-coder"

# 音声入力。認識はこのコンピューターの中だけで行います。
# [voice]
# model = "C:/models/ggml-small.bin"   # 書かなければ、画面で選んだもの
# language = "ja"                # en など。auto なら聞き分ける
# symbols = true                 # コードの中では「かっこ」「セミコロン」などを記号に直す
# [voice.words]                  # 言葉を足す。文字の端の空白は、隣との間を空ける
# "標準出力" = "std::cout << "

# ショートカット。空の文字列にすると外せます。
# [keys]
# "ctrl+d" = "edit.duplicate_line"
)";
}

std::filesystem::path settings_path() {
#ifdef _WIN32
    return base::environment_path("APPDATA").value_or(".") / "Velox" / "settings.toml";
#else
    const auto home = base::environment_path("HOME").value_or(".");
    return base::environment_path("XDG_CONFIG_HOME").value_or(home / ".config") / "velox" /
           "settings.toml";
#endif
}

} // namespace velox::settings
