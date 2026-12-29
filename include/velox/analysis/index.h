// Domain: analysis
// プロジェクトの記号の索引。ファイルごとの定義の一覧をまとめ、変わったファイルだけを作り直す。
#pragma once
#include "velox/base/jobs.h"
#include "velox/project/files.h"
#include "velox/syntax/outline.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace velox::analysis {

/// ファイルが変わったかを見分ける値。
struct Stamp {
    std::int64_t modified = 0;
    std::uint64_t size = 0;
    bool operator==(const Stamp&) const = default;
};

/// 1 つのファイルの記号。作ったあとは変えない。
struct FileRecord {
    std::string path; // FileList::paths と同じ書き方
    Stamp stamp;
    syntax::Outline outline;
};
using RecordPtr = std::shared_ptr<const FileRecord>;

/// ある時点の索引。作ったあとは変えない。
struct Index {
    std::vector<RecordPtr> files; // path の順
    [[nodiscard]] const FileRecord* find(std::string_view path) const noexcept;
    [[nodiscard]] std::size_t symbol_count() const noexcept;
};
using IndexPtr = std::shared_ptr<const Index>;

struct Place {
    RecordPtr file;
    std::uint32_t symbol = 0; // file->outline.symbols の番号
    [[nodiscard]] const syntax::Symbol& get() const noexcept {
        return file->outline.symbols[symbol];
    }
    [[nodiscard]] std::string_view name() const noexcept { return file->outline.name(get()); }
    [[nodiscard]] std::string_view scope() const noexcept { return file->outline.scope(get()); }
};

/// path のファイルに使う文法。索引に入れないファイルなら null。
inline constexpr std::size_t kLargestFile = 4 * 1024 * 1024; // これより大きなファイルは調べない
using GrammarFor = std::function<const syntax::Grammar*(std::string_view path)>;

/// files の索引を作る。before にあり変わっていないファイルは使い回す。打ち切ったら null。
/// 取得、整形、保存の 3 段を Canalis
/// のパイプラインとして、ファイルの小さなまとまりごとに並列に動かす。
[[nodiscard]] IndexPtr build(const project::FileList& files, const IndexPtr& before,
                             const GrammarFor& grammar, base::JobPool& pool,
                             const base::CancelFlag& cancel);

/// root の索引を置くフォルダー。プロジェクトの中には作らない。
[[nodiscard]] std::filesystem::path cache_folder(const std::filesystem::path& root);
/// folder に JSONL で書く。1 行が 1 ファイル分。並べて読めるように、いくつかに分ける。
[[nodiscard]] std::expected<void, std::string> save(const Index& index,
                                                    const std::filesystem::path& folder,
                                                    base::JobPool& pool);
/// 書いてある分だけ読む。無い、壊れている、古い形の所は入らない。
[[nodiscard]] IndexPtr load(const std::filesystem::path& folder, base::JobPool& pool);

/// 名前がぴったり同じもの。中身のある定義が先。
[[nodiscard]] std::vector<Place> find(const Index& index, std::string_view name);
/// 打った文字に近いもの。近い順に limit 個まで。"Reader::next" のように外側の名前も書ける。
[[nodiscard]] std::vector<Place> search(const Index& index, std::string_view query,
                                        std::size_t limit, base::JobPool& pool);

} // namespace velox::analysis
