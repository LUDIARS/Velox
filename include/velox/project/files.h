// Domain: project
// プロジェクトのファイルの一覧。.gitignore を守って並列にたどる。
#pragma once
#include "velox/base/jobs.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace velox::project {

struct FileList {
    std::filesystem::path root;
    std::vector<std::string> paths; // root からの相対。UTF-8 で区切りは /。名前の順
    bool truncated = false;         // 多すぎて途中でやめた
    bool cancelled = false;
};
inline constexpr std::size_t kMaxFiles = 500'000;

/// path (ファイルかフォルダー) を含む、いちばん近い Git のリポジトリの根。無ければ空。
[[nodiscard]] std::filesystem::path find_root(const std::filesystem::path& path);
[[nodiscard]] FileList list_files(const std::filesystem::path& root, base::JobPool& pool,
                                  const base::CancelFlag& cancel, std::size_t limit = kMaxFiles);

/// 文字のファイルを UTF-8 で読む。読めない、大きすぎる、文字でない (NUL を含む) なら空。
[[nodiscard]] std::optional<std::string> read_text(const std::filesystem::path& path,
                                                   std::size_t limit);

} // namespace velox::project
