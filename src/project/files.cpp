// Domain: project
#include "velox/project/files.h"

#include "velox/base/wide.h"
#include "velox/project/ignore.h"
#include "velox/text/encoding.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <system_error>
#include <utility>

namespace velox::project {
namespace {

struct Folder {
    std::string path; // 根からの相対。空でなければ / で終わる
    std::shared_ptr<const IgnoreStack> ignore;
};
struct Listing {
    std::vector<std::string> files;
    std::vector<Folder> folders;
};

std::shared_ptr<const IgnoreStack> read_ignore(const std::filesystem::path& file,
                                               const std::string& base,
                                               std::shared_ptr<const IgnoreStack> parent) {
    const auto text = text::read_file(file);
    if (!text) return parent;
    auto rules = IgnoreRules::parse(*text);
    if (rules.empty()) return parent;
    return std::make_shared<const IgnoreStack>(
        IgnoreStack{.parent = std::move(parent), .rules = std::move(rules), .base = base});
}

Listing read_folder(const std::filesystem::path& root, const Folder& folder) {
    Listing out;
    const auto path = root / base::path_from_utf8(folder.path);
    std::vector<std::pair<std::string, bool>> entries;
    bool has_rules = false;
    std::error_code error;
    for (std::filesystem::directory_iterator
             at(path, std::filesystem::directory_options::skip_permission_denied, error),
         end;
         !error && at != end; at.increment(error)) {
        std::error_code ignored;
        const auto status = at->symlink_status(ignored);
        if (ignored) continue;
        std::string name = base::path_to_utf8(at->path().filename());
        // リンクの先のフォルダーには入らない (同じ所を回り続けないため)。
        const bool directory = std::filesystem::is_directory(status);
        if (!directory && !at->is_regular_file(ignored)) continue;
        if (name == ".gitignore") has_rules = true;
        if (name != ".git") entries.emplace_back(std::move(name), directory);
    }
    const auto ignore =
        has_rules ? read_ignore(path / ".gitignore", folder.path, folder.ignore) : folder.ignore;
    for (auto& [name, directory] : entries) {
        std::string relative = folder.path + name;
        if (is_ignored(ignore.get(), relative, directory)) continue;
        if (directory)
            out.folders.push_back({relative + "/", ignore});
        else
            out.files.push_back(std::move(relative));
    }
    return out;
}

} // namespace

std::filesystem::path find_root(const std::filesystem::path& path) {
    std::error_code error;
    auto folder = std::filesystem::is_directory(path, error) ? path : path.parent_path();
    while (!folder.empty()) {
        if (std::filesystem::exists(folder / ".git", error)) return folder;
        if (folder == folder.parent_path()) break;
        folder = folder.parent_path();
    }
    return {};
}

FileList list_files(const std::filesystem::path& root, base::JobPool& pool,
                    const base::CancelFlag& cancel, std::size_t limit) {
    FileList out;
    out.root = root;
    std::vector<Folder> level{{"", read_ignore(root / ".git" / "info" / "exclude", "", nullptr)}};
    while (!level.empty() && !cancel.cancelled() && !out.truncated) {
        std::vector<Listing> listings(level.size());
        pool.parallel_for(level.size(), base::Priority::Low, [&](std::size_t i) {
            if (!cancel.cancelled()) listings[i] = read_folder(root, level[i]);
        });
        level.clear();
        for (auto& listing : listings) {
            std::ranges::move(listing.files, std::back_inserter(out.paths));
            std::ranges::move(listing.folders, std::back_inserter(level));
        }
        out.truncated = out.paths.size() > limit;
    }
    out.cancelled = cancel.cancelled();
    std::ranges::sort(out.paths);
    if (out.truncated) out.paths.resize(limit);
    return out;
}

std::optional<std::string> read_text(const std::filesystem::path& path, std::size_t limit) {
    auto bytes = text::read_file(path, limit);
    if (!bytes) return std::nullopt;
    const auto encoding = text::detect_encoding(*bytes);
    if (encoding == text::Encoding::Utf16Le || encoding == text::Encoding::Utf16Be)
        return text::decode(*bytes, encoding);
    if (std::string_view(*bytes).substr(0, 8192).contains('\0')) return std::nullopt;
    if (!text::is_utf8(encoding)) return text::decode(*bytes, encoding);
    if (encoding == text::Encoding::Utf8Bom) bytes->erase(0, 3);
    return std::move(*bytes);
}

} // namespace velox::project
