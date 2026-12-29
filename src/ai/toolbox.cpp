// Domain: ai
#include "velox/ai/toolbox.h"

#include "velox/base/unicode.h"
#include "velox/base/wide.h"
#include "velox/editor/commands.h"
#include "velox/editor/diff.h"
#include "velox/project/grep.h"
#include "velox/project/ignore.h"
#include "velox/search/pattern.h"
#include "wire.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <utility>

namespace velox::ai {
namespace {

using detail::Json;

constexpr std::size_t kLargestRead = 8 * 1024 * 1024;
constexpr std::size_t kMostText = 60'000; // 1 回の結果で返す長さ (バイト)

/// 1 つの引数の形。
Json field(const char* type, const char* description) {
    return {{"type", type}, {"description", description}};
}

Tool tool(const char* name, const char* description, Json properties, Json required) {
    const Json schema{{"type", "object"},
                      {"properties", std::move(properties)},
                      {"required", std::move(required)},
                      {"additionalProperties", false}};
    return {name, description, schema.dump()};
}

std::string shortened(std::string text) {
    if (text.size() <= kMostText) return text;
    text.resize(base::floor_boundary(text, kMostText));
    return text + "\n(長いので、ここまでにしました。範囲か条件を絞ってください)\n";
}

/// 根からの相対で、外に出ない書き方か。
bool stays_inside(std::string_view path) {
    if (path.empty() || path.starts_with('/') || path.contains('\\') || path.contains(':'))
        return false;
    while (!path.empty()) {
        const std::size_t slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part == "." || part == ".." || part == ".git") return false;
        path = slash == std::string_view::npos ? std::string_view() : path.substr(slash + 1);
    }
    return true;
}

std::size_t occurrences(std::string_view text, std::string_view part) {
    std::size_t count = 0;
    for (std::size_t at = 0; (at = text.find(part, at)) != std::string_view::npos; ++at) ++count;
    return count;
}

} // namespace

bool is_private(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    std::string name(slash == std::string_view::npos ? path : path.substr(slash + 1));
    std::ranges::transform(name, name.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    });
    // 書き方の見本は、中身が秘密ではない。
    for (const char* sample : {".example", ".sample", ".template"})
        if (name.ends_with(sample)) return false;
    static constexpr std::array kPatterns{".env",
                                          ".env.*",
                                          "*.env",
                                          "*.pem",
                                          "*.key",
                                          "*.pfx",
                                          "*.p12",
                                          "*.jks",
                                          "*.keystore",
                                          "*.kdbx",
                                          "*.ppk",
                                          "id_rsa*",
                                          "id_dsa*",
                                          "id_ecdsa*",
                                          "id_ed25519*",
                                          ".netrc",
                                          "_netrc",
                                          ".npmrc",
                                          ".pypirc",
                                          ".pgpass",
                                          ".htpasswd",
                                          "credentials",
                                          "credentials.*",
                                          "secrets",
                                          "secrets.*",
                                          "*.secret",
                                          "*.secrets",
                                          "*.tfstate",
                                          "*.tfvars",
                                          ".git-credentials",
                                          "service-account*.json",
                                          "service_account*.json"};
    return std::ranges::any_of(
        kPatterns, [&](const char* pattern) { return project::glob_match(pattern, name); });
}

Toolbox::Toolbox(Workspace workspace, base::JobPool& pool)
    : workspace_(std::move(workspace)), pool_(&pool) {
    if (!workspace_.files) return;
    auto shown = std::make_shared<project::FileList>(*workspace_.files);
    std::erase_if(shown->paths, [](const std::string& path) { return is_private(path); });
    workspace_.files = std::move(shown);
}

std::vector<Tool> Toolbox::tools() {
    return {
        tool("search_text",
             "プロジェクトの全ファイルから文字列か正規表現 (RE2 の書き方) を探し、"
             "path と行番号と行の中身を返す。使っている所を調べるときはまずこれを使う。",
             {{"pattern", field("string", "探す文字列か正規表現")},
              {"regex", field("boolean", "正規表現なら true。省くと、ただの文字列")},
              {"include", field("string", "対象の glob。例: *.cpp src/** 。省くとすべて")}},
             Json::array({"pattern"})),
        tool("find_symbol",
             "型、関数、メンバー、マクロの定義を名前で探し、path と行番号を返す (C++ だけ)。"
             "正しい名前が分からなくても、一部で探せる。",
             {{"name", field("string", "名前。Foo::bar のように外側の名前も書ける")}},
             Json::array({"name"})),
        tool("list_files", "プロジェクトのファイルの path を並べる。",
             {{"include", field("string", "対象の glob。省くとすべて")}}, Json::array()),
        tool("read_file", "ファイルを行番号付きで読む。長いファイルは範囲を指定する。",
             {{"path", field("string", "プロジェクトの根からの相対の path")},
              {"first_line", field("integer", "読み始める行。1 始まり。省くと先頭から")},
              {"last_line", field("integer", "読み終わる行。省くと末尾まで")}},
             Json::array({"path"})),
        tool("propose_edit",
             "ファイルの一部の書き換えを提案する。提案は差分として利用者に見せ、採用するかは"
             "利用者が決める。old_text はファイルの中でちょうど 1 か所だけに現れるように、"
             "前後の行を含めて、字下げも含めて正確に写す。新しいファイルは old_text を空にする。",
             {{"path", field("string", "プロジェクトの根からの相対の path")},
              {"old_text", field("string", "今の中身 (行番号は付けない)")},
              {"new_text", field("string", "置き換えた後の中身")}},
             Json::array({"path", "old_text", "new_text"}))};
}

std::string Toolbox::describe(const ToolCall& call) {
    const auto input = Json::parse(call.input, nullptr, false);
    if (call.name == "search_text")
        return "「" + detail::string_at(input, "pattern") + "」を探しています";
    if (call.name == "find_symbol")
        return detail::string_at(input, "name") + " の定義を探しています";
    if (call.name == "list_files") return "ファイルの一覧を見ています";
    if (call.name == "read_file") return detail::string_at(input, "path") + " を読んでいます";
    if (call.name == "propose_edit")
        return detail::string_at(input, "path") + " の書き換えを提案しています";
    return call.name;
}

bool Toolbox::listed(std::string_view path) const {
    return workspace_.files && std::ranges::binary_search(workspace_.files->paths, path);
}

std::optional<std::string> Toolbox::read(const std::string& path) const {
    if (const auto draft = drafts_.find(path); draft != drafts_.end()) return draft->second.after;
    if (!listed(path)) return std::nullopt;
    if (const auto open = workspace_.unsaved.find(path); open != workspace_.unsaved.end())
        return open->second.size() <= kLargestRead ? std::optional(open->second.str())
                                                   : std::nullopt;
    return project::read_text(workspace_.files->root / base::path_from_utf8(path), kLargestRead);
}

ToolResult Toolbox::run(const ToolCall& call, const base::CancelFlag& cancel) {
    const auto good = [&](std::string text) {
        return ToolResult{call.id, shortened(std::move(text)), false};
    };
    const auto bad = [&](std::string text) { return ToolResult{call.id, std::move(text), true}; };
    const auto input = Json::parse(call.input, nullptr, false);
    if (!input.is_object()) return bad("引数を JSON として読めません");
    const auto text = [&](const char* key) { return detail::string_at(input, key); };
    if (!workspace_.files) return bad("フォルダーが開かれていないので、ファイルは見られません");

    if (call.name == "search_text") {
        const bool regex =
            input.contains("regex") && input["regex"].is_boolean() && input["regex"].get<bool>();
        const std::string wanted = text("pattern");
        if (wanted.empty()) return bad("pattern が空です");
        const auto pattern =
            search::Pattern::compile({.text = wanted, .regex = regex, .match_case = true});
        if (!pattern) return bad("正規表現の誤り: " + pattern.error().message);
        std::vector<project::FileHits> found;
        const auto summary =
            project::grep(*workspace_.files, *pattern, {.include = text("include"), .limit = 400},
                          workspace_.unsaved, *pool_, cancel,
                          [&](project::FileHits hits) { found.push_back(std::move(hits)); });
        std::ranges::sort(found, {}, &project::FileHits::path);
        std::string out;
        for (const auto& file : found) out += project::format_hits(file);
        if (found.empty()) return good("見つかりません");
        return good(out + std::to_string(summary.lines) + " 行、" + std::to_string(found.size()) +
                    " ファイル" + (summary.truncated ? " (多いので途中まで)" : "") + "\n");
    }
    if (call.name == "find_symbol") {
        if (!workspace_.index) return bad("索引がまだありません。search_text を使ってください");
        const std::string name = text("name");
        auto places = analysis::find(*workspace_.index, name);
        if (places.empty()) places = analysis::search(*workspace_.index, name, 30, *pool_);
        std::string out;
        for (const auto& place : places) {
            if (is_private(place.file->path)) continue;
            const auto scope = place.scope();
            out += place.file->path + ":" + std::to_string(place.get().line + 1) + ": " +
                   std::string(syntax::to_string(place.get().kind)) +
                   (place.get().definition ? " " : " (宣言) ") +
                   (scope.empty() ? std::string() : std::string(scope) + "::") +
                   std::string(place.name()) + "\n";
        }
        return good(out.empty() ? "見つかりません" : std::move(out));
    }
    if (call.name == "list_files") {
        std::string out;
        const std::string include = text("include");
        for (const auto& path : workspace_.files->paths)
            if (project::included(include, path)) out += path + "\n";
        return good(out.empty() ? "見つかりません" : std::move(out));
    }
    const std::string path = text("path");
    if (call.name == "read_file") {
        const auto content = read(path);
        if (!content) return bad("読めるファイルではありません: " + path);
        const auto lines = editor::split_lines(*content);
        const auto first = static_cast<std::size_t>(
            std::max<std::int64_t>(detail::number_at(input, "first_line"), 1));
        const std::int64_t wanted = detail::number_at(input, "last_line");
        const std::size_t last =
            wanted > 0 ? std::min(static_cast<std::size_t>(wanted), lines.size()) : lines.size();
        std::string out;
        for (std::size_t i = first; i <= last && out.size() <= kMostText; ++i) {
            out += std::to_string(i) + "\t" + std::string(lines[i - 1]);
            if (!out.ends_with('\n')) out += '\n';
        }
        return good(out.empty() ? "(その範囲に行はありません。全部で " +
                                      std::to_string(lines.size()) + " 行です)"
                                : std::move(out));
    }
    if (call.name == "propose_edit") {
        if (!stays_inside(path) || is_private(path))
            return bad("この path には提案できません: " + path);
        std::string before = text("old_text");
        std::string after = text("new_text");
        const auto content = read(path);
        if (!content) {
            if (!before.empty() || listed(path))
                return bad("読めるファイルではありません: " + path);
            if (workspace_.files &&
                std::filesystem::exists(workspace_.files->root / base::path_from_utf8(path)))
                return bad("すでにあるファイルです。ただし読めないので、書き換えられません: " +
                           path);
            drafts_[path] = {{}, std::move(after), true};
            return good("新しいファイルとして提案しました");
        }
        // モデルは LF で書くので、CRLF のファイルに合わせる。
        if (content->contains("\r\n")) {
            before = editor::with_line_breaks(before, "\r\n");
            after = editor::with_line_breaks(after, "\r\n");
        }
        if (before.empty()) return bad("old_text が空です。すでにあるファイルです");
        const std::size_t count = occurrences(*content, before);
        if (count != 1)
            return bad(count == 0
                           ? "old_text がファイルに見つかりません。read_file で確かめてください"
                           : "old_text が " + std::to_string(count) +
                                 " か所にあります。前後の行を足してください");
        std::string changed = *content;
        changed.replace(changed.find(before), before.size(), after);
        if (const auto draft = drafts_.find(path); draft != drafts_.end())
            draft->second.after = std::move(changed);
        else
            drafts_[path] = {*content, std::move(changed), false};
        return good("提案しました");
    }
    return bad("この名前の道具はありません: " + call.name);
}

std::vector<FileEdit> Toolbox::edits() const {
    std::vector<FileEdit> out;
    for (const auto& [path, draft] : drafts_)
        if (draft.before != draft.after || draft.created)
            out.push_back({path, draft.before, draft.after, draft.created});
    return out;
}

} // namespace velox::ai
