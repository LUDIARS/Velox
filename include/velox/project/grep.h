// Domain: project
// プロジェクト全体の検索と、結果の一覧の読み書き。一覧は文字として編集でき、直した行を元のファイルへ戻せる。
#pragma once
#include "velox/base/jobs.h"
#include "velox/project/files.h"
#include "velox/search/pattern.h"
#include "velox/text/text.h"

#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace velox::project {

struct Hit {
    std::size_t line = 0; // 1 始まり
    std::string text;     // 行の中身 (改行を除く)。長すぎる行は途中まで
    bool shortened = false;
    std::vector<search::Match> matches; // text の中の位置
};
struct FileHits {
    std::string path; // FileList::paths と同じ書き方
    std::vector<Hit> hits;
};

struct GrepOptions {
    std::string include;        // glob を空白かカンマで区切ったもの。空ならすべて。! で始めると除く
    std::size_t limit = 20'000; // 見つける行の数の上限
};
struct GrepSummary {
    std::size_t files = 0; // 一致のあったファイル
    std::size_t lines = 0;
    std::size_t searched = 0; // 調べたファイル
    bool truncated = false;
};
[[nodiscard]] bool included(std::string_view include, std::string_view path);

/// files を並列に調べ、一致のあったファイルごとに sink を呼ぶ
/// (どのスレッドからも呼ばれ、同時には呼ばれない)。 unsaved
/// にあるファイルは、ディスクではなくその版を調べる。中身が文字でないファイルは飛ばす。
GrepSummary grep(const FileList& files, const search::Pattern& pattern, const GrepOptions& options,
                 const std::map<std::string, text::Text>& unsaved, base::JobPool& pool,
                 const base::CancelFlag& cancel, const std::function<void(FileHits)>& sink);

/// 一覧の中の 1 ファイル分。path の行と、「  行番号: 中身」の行が続く。
[[nodiscard]] std::string format_hits(const FileHits& hits);

/// 一覧の 1 行が指す場所。
struct Location {
    std::string path;
    std::size_t line = 0; // ファイル名の行では 0
    std::string text;
};
/// 一覧の全体を読む。結果の行でない行は飛ばす。
[[nodiscard]] std::vector<Location> parse_results(std::string_view listing);
/// 一覧の at を含む行が指す場所。
[[nodiscard]] std::expected<Location, std::string> location_at(const text::Text& listing,
                                                               std::size_t at);

struct ApplySummary {
    std::size_t lines = 0, files = 0;
    std::vector<std::string> conflicts; // 書き戻せなかった行と理由
};
/// original と edited
/// を比べ、変わった行を元のファイルに書く。検索した後にファイルの側の行が変わっていたら、その行は書かない。
[[nodiscard]] ApplySummary apply_edits(const std::filesystem::path& root,
                                       std::span<const Location> original,
                                       std::span<const Location> edited);

} // namespace velox::project
