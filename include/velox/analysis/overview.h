// Domain: analysis
// プロジェクトの短い地図。種類、ビルドの方法、フォルダーごとの中身と依存。人が読み、AI にも渡す。
#pragma once
#include "velox/analysis/index.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace velox::analysis {

/// 見つけた構成ファイル 1 つ。
struct BuildSystem {
    std::string name;    // "CMake" など
    std::string file;    // 根からの相対
    std::string command; // ビルドの方法の目安。無ければ空
    bool operator==(const BuildSystem&) const = default;
};

struct Folder {
    std::string path; // 根なら空
    std::size_t files = 0;
    std::string main_extension;                            // いちばん多い拡張子
    std::vector<std::string> symbols;                      // 主な型と関数の名前
    std::vector<std::pair<std::string, std::size_t>> uses; // 取り込んでいるフォルダーと、その数
};

struct Overview {
    std::vector<BuildSystem> builds;
    std::vector<Folder> folders; // ファイルの多い順
    std::size_t files = 0;
    std::size_t symbols = 0;
};

/// 取り込みの書き方 ("velox/text/text.h") が指すファイル。from
/// のファイルと同じフォルダーのものが先。
[[nodiscard]] std::optional<std::string> resolve_include(const project::FileList& files,
                                                         std::string_view target,
                                                         std::string_view from);

[[nodiscard]] Overview overview(const project::FileList& files, const Index& index);
/// Markdown にする。folders は上から limit 個まで。
[[nodiscard]] std::string to_markdown(const Overview& overview, std::string_view name,
                                      std::size_t limit);

} // namespace velox::analysis
