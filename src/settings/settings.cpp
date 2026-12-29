// Domain: settings
#include "velox/settings/settings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <utility>

#define TOML_EXCEPTIONS 0
#include "velox/base/wide.h"

#include <toml++/toml.hpp>

namespace velox::settings {
namespace {

const Language kPlain{.name = "テキスト", .extensions = {}, .tab_width = 4, .insert_spaces = true};

std::vector<Language> default_languages() {
    return {
        {"C++",
         {"cpp", "cc", "cxx", "c", "h", "hh", "hpp", "hxx", "inl", "ipp", "ixx", "cppm"},
         4,
         true},
        {"GLSL", {"glsl", "vert", "frag", "comp", "geom", "hlsl"}, 4, true},
        {"CMake", {"cmake"}, 2, true},
        {"Python", {"py"}, 4, true},
        {"Rust", {"rs"}, 4, true},
        {"TypeScript", {"ts", "tsx", "js", "jsx", "mjs"}, 2, true},
        {"JSON", {"json", "jsonc"}, 2, true},
        {"TOML", {"toml"}, 2, true},
        {"YAML", {"yml", "yaml"}, 2, true},
        {"Markdown", {"md", "markdown"}, 2, true},
        {"Makefile", {"mk", "makefile"}, 4, false},
        {"Go", {"go"}, 4, false},
    };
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
        Language language =
            known != languages.end()
                ? *known
                : Language{.name = *name, .extensions = {}, .tab_width = 4, .insert_spaces = true};
        reader.read("extensions", language.extensions);
        for (auto& extension : language.extensions)
            extension = lower(extension.starts_with('.') ? extension.substr(1) : extension);
        reader.read("tab_width", language.tab_width, 1, 16);
        reader.read("insert_spaces", language.insert_spaces);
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

const Theme& Settings::theme(bool system_dark) const noexcept {
    const bool use_dark =
        appearance == Appearance::Dark || (appearance == Appearance::System && system_dark);
    return use_dark ? dark : light;
}

Settings defaults() {
    Settings settings;
    settings.languages = default_languages();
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
        read_theme(root, "light", settings.light, out.problems);
        read_theme(root, "dark", settings.dark, out.problems);
    }
    read_languages(root, settings.languages, out.problems);
    read_keys(root, settings.keys, out.problems);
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

# ショートカット。空の文字列にすると外せます。
# [keys]
# "ctrl+d" = "edit.duplicate_line"
)";
}

std::filesystem::path settings_path() {
#ifdef _WIN32
    const wchar_t* const base = _wgetenv(L"APPDATA");
    return (base != nullptr ? std::filesystem::path(base) : std::filesystem::path(L".")) /
           L"Velox" / L"settings.toml";
#else
    if (const char* const base = std::getenv("XDG_CONFIG_HOME"); base != nullptr && *base != '\0')
        return std::filesystem::path(base) / "velox" / "settings.toml";
    const char* const home = std::getenv("HOME");
    return std::filesystem::path(home != nullptr ? home : ".") / ".config" / "velox" /
           "settings.toml";
#endif
}

} // namespace velox::settings
