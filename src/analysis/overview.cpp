// Domain: analysis
#include "velox/analysis/overview.h"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <unordered_map>

namespace velox::analysis {
namespace {

std::string_view name_of(std::string_view path) noexcept {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}
std::string_view folder_of(std::string_view path) noexcept {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
}
std::string_view extension_of(std::string_view path) noexcept {
    const auto name = name_of(path);
    const std::size_t dot = name.rfind('.');
    return dot == std::string_view::npos || dot == 0 ? std::string_view() : name.substr(dot + 1);
}

struct RuleView {
    std::string_view file; // . で始まれば拡張子
    std::string_view name;
    std::string_view command;
};
constexpr std::array<RuleView, 15> kRules{{
    {"CMakeLists.txt", "CMake", "cmake -S . -B build && cmake --build build"},
    {"Cargo.toml", "Cargo (Rust)", "cargo build"},
    {"package.json", "npm", "npm install && npm run build"},
    {".sln", "Visual Studio", "msbuild"},
    {".vcxproj", "Visual Studio C++", "msbuild"},
    {"ProjectVersion.txt", "Unity", ""},
    {"go.mod", "Go", "go build ./..."},
    {"pyproject.toml", "Python", "pip install -e ."},
    {"build.gradle", "Gradle", "gradle build"},
    {"build.gradle.kts", "Gradle", "gradle build"},
    {"pom.xml", "Maven", "mvn package"},
    {"meson.build", "Meson", "meson setup build && meson compile -C build"},
    {"BUILD.bazel", "Bazel", "bazel build //..."},
    {"Makefile", "Make", "make"},
    {"Package.swift", "Swift", "swift build"},
}};

/// 種類ごとに、根にいちばん近い 1 つだけを取る。
std::vector<BuildSystem> find_builds(const std::vector<std::string>& paths) {
    std::map<std::string_view, const std::string*> best;
    const auto depth = [](std::string_view path) { return std::ranges::count(path, '/'); };
    for (const auto& path : paths)
        for (const auto& rule : kRules) {
            const bool hit =
                rule.file.starts_with('.') ? path.ends_with(rule.file) : name_of(path) == rule.file;
            if (!hit) continue;
            auto& at = best[rule.name];
            if (at == nullptr || depth(path) < depth(*at)) at = &path;
        }
    std::vector<BuildSystem> out;
    for (const auto& rule : kRules)
        if (const auto at = best.find(rule.name); at != best.end()) {
            out.push_back({std::string(rule.name), *at->second,
                           at->second->contains('/') ? std::string() : std::string(rule.command)});
            best.erase(at);
        }
    std::ranges::stable_sort(out, {}, [&](const BuildSystem& item) { return depth(item.file); });
    return out;
}

/// 取り込みの書き方が指すファイルを、末尾の一致で探す。
class Resolver {
public:
    explicit Resolver(const std::vector<std::string>& paths) {
        for (const auto& path : paths) by_name_.emplace(name_of(path), &path);
    }
    [[nodiscard]] const std::string* find(std::string_view target, std::string_view from) const {
        while (target.starts_with("./")) target.remove_prefix(2);
        while (target.starts_with("../")) target.remove_prefix(3);
        const std::string* best = nullptr;
        const auto [begin, end] = by_name_.equal_range(name_of(target));
        for (auto it = begin; it != end; ++it) {
            const std::string& path = *it->second;
            if (!path.ends_with(target) ||
                (path.size() > target.size() && path[path.size() - target.size() - 1] != '/'))
                continue;
            if (folder_of(path) == folder_of(from)) return &path; // 同じフォルダーが先
            if (best == nullptr || path.size() < best->size()) best = &path;
        }
        return best;
    }

private:
    std::unordered_multimap<std::string_view, const std::string*> by_name_;
};

template <typename Map>
std::vector<std::pair<std::string, std::size_t>> by_count(const Map& map) {
    std::vector<std::pair<std::string, std::size_t>> out(map.begin(), map.end());
    std::ranges::stable_sort(out, std::greater<>{}, &std::pair<std::string, std::size_t>::second);
    return out;
}

} // namespace

std::optional<std::string> resolve_include(const project::FileList& files, std::string_view target,
                                           std::string_view from) {
    const auto* const path = Resolver(files.paths).find(target, from);
    return path == nullptr ? std::nullopt : std::optional(*path);
}

Overview overview(const project::FileList& files, const Index& index) {
    struct Counting {
        std::size_t files = 0;
        std::map<std::string, std::size_t> extensions, uses;
        std::vector<std::string> symbols;
    };
    std::map<std::string, Counting> folders;
    for (const auto& path : files.paths) {
        auto& folder = folders[std::string(folder_of(path))];
        ++folder.files;
        ++folder.extensions[std::string(extension_of(path))];
    }
    const Resolver resolver(files.paths);
    for (const auto& file : index.files) {
        const std::string from(folder_of(file->path));
        auto& folder = folders[from];
        for (const auto& target : file->outline.includes)
            if (const auto* const path = resolver.find(target, file->path))
                if (const std::string to(folder_of(*path)); to != from) ++folder.uses[to];
        // 型の名前が、そのフォルダーの役割をいちばんよく表す。
        for (const auto& symbol : file->outline.symbols)
            if (symbol.kind == syntax::SymbolKind::Type && symbol.definition &&
                folder.symbols.size() < 200)
                folder.symbols.emplace_back(file->outline.name(symbol));
    }
    Overview out{.builds = find_builds(files.paths),
                 .folders = {},
                 .files = files.paths.size(),
                 .symbols = index.symbol_count()};
    for (auto& [path, folder] : folders) {
        const auto extensions = by_count(folder.extensions);
        std::ranges::sort(folder.symbols);
        const auto same = std::ranges::unique(folder.symbols);
        folder.symbols.erase(same.begin(), same.end());
        out.folders.push_back({.path = path,
                               .files = folder.files,
                               .main_extension = extensions.empty() ? "" : extensions[0].first,
                               .symbols = std::move(folder.symbols),
                               .uses = by_count(folder.uses)});
    }
    std::ranges::stable_sort(out.folders, std::greater<>{}, &Folder::files);
    return out;
}

std::string to_markdown(const Overview& overview, std::string_view name, std::size_t limit) {
    std::string out = "# " + std::string(name) + "\n\n";
    out += std::to_string(overview.files) + " ファイル、" + std::to_string(overview.symbols) +
           " 個の定義\n\n## 構成\n\n";
    if (overview.builds.empty()) out += "- 知っているビルドの構成ファイルはありません\n";
    for (const auto& build : overview.builds) {
        out += "- " + build.name + ": `" + build.file + "`";
        if (!build.command.empty()) out += "。ビルドの目安 `" + build.command + "`";
        out += "\n";
    }
    out += "\n## フォルダー\n\n";
    for (const auto& folder : overview.folders | std::views::take(limit)) {
        out += "- `" + (folder.path.empty() ? std::string(".") : folder.path) + "` " +
               std::to_string(folder.files) + " ファイル";
        if (!folder.main_extension.empty()) out += " (主に ." + folder.main_extension + ")";
        const auto list = [&](std::string_view title, const auto& items, const auto& text) {
            if (items.empty()) return;
            out += "。" + std::string(title) + " ";
            constexpr std::size_t kShown = 8;
            for (std::size_t i = 0; i < std::min(items.size(), kShown); ++i)
                out += (i > 0 ? "、" : "") + text(items[i]);
            if (items.size() > kShown) out += " ほか";
        };
        list("使う先:", folder.uses,
             [](const auto& item) { return item.first.empty() ? std::string(".") : item.first; });
        list("型:", folder.symbols, [](const std::string& item) { return item; });
        out += "\n";
    }
    if (overview.folders.size() > limit)
        out += "- ほか " + std::to_string(overview.folders.size() - limit) + " フォルダー\n";
    return out;
}

} // namespace velox::analysis
