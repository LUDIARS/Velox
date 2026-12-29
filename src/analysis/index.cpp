// Domain: analysis
#include "velox/analysis/index.h"

#include "pipeline.h"
#include "velox/base/fuzzy.h"
#include "velox/base/log.h"
#include "velox/base/wide.h"

#include <canalis/runner/runner.hpp>

#include <algorithm>
#include <iterator>
#include <mutex>
#include <ranges>
#include <system_error>
#include <utility>

namespace velox::analysis {
namespace {

constexpr std::size_t kBatch = 16; // 1 回のパイプラインで扱うファイルの数

Stamp stamp_of(const std::filesystem::path& path) {
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(path, error);
    if (error) return {};
    const auto size = std::filesystem::file_size(path, error);
    if (error) return {};
    return {.modified = static_cast<std::int64_t>(modified.time_since_epoch().count()),
            .size = size};
}

struct Target {
    std::string path;
    Stamp stamp;
};

std::vector<RecordPtr> run(const std::filesystem::path& root, std::span<const Target> targets,
                           const GrammarFor& grammar, const base::CancelFlag& cancel) {
    std::vector<RecordPtr> out;
    FileSource source(root);
    SymbolTransform transform(grammar, cancel);
    RecordSink sink(out);
    auto files = canalis::Json::array();
    for (const auto& target : targets)
        files.push_back({{"path", target.path},
                         {"modified", target.stamp.modified},
                         {"size", target.stamp.size}});
    canalis::core::Manifest manifest;
    manifest.pipeline = "velox-symbols";
    manifest.sources.push_back({std::string(source.name()), {{"files", std::move(files)}}});
    manifest.transform = std::string(transform.name());
    manifest.save.push_back({std::string(sink.name()), std::string(sink.accepts()), {}});
    canalis::runner::PipelineDeps deps;
    deps.sources.emplace(source.name(), &source);
    deps.transforms.emplace(transform.name(), &transform);
    deps.sinks.emplace(sink.name(), &sink);
    // Canalis は失敗を例外で知らせる。索引に入らないだけなので、記録して先へ進む。
    try {
        for (const auto& error : canalis::runner::run_pipeline(manifest, deps).errors)
            base::log_error("プロジェクト解析: " + error.stage + ": " + error.detail);
    } catch (const std::exception& error) {
        base::log_error(std::string("プロジェクト解析: ") + error.what());
    }
    return out;
}

} // namespace

const FileRecord* Index::find(std::string_view path) const noexcept {
    const auto at = std::ranges::lower_bound(
        files, path, {}, [](const RecordPtr& file) -> std::string_view { return file->path; });
    return at != files.end() && (*at)->path == path ? at->get() : nullptr;
}

std::size_t Index::symbol_count() const noexcept {
    std::size_t count = 0;
    for (const auto& file : files) count += file->outline.symbols.size();
    return count;
}

IndexPtr build(const project::FileList& files, const IndexPtr& before, const GrammarFor& grammar,
               base::JobPool& pool, const base::CancelFlag& cancel) {
    std::vector<const std::string*> wanted;
    for (const auto& path : files.paths)
        if (grammar(path) != nullptr) wanted.push_back(&path);
    // 変わったファイルを見つける。
    std::vector<Target> changed;
    std::vector<RecordPtr> kept;
    std::mutex mutex; // changed、kept、made を守る
    constexpr std::size_t kStat = 256;
    pool.parallel_for(
        (wanted.size() + kStat - 1) / kStat, base::Priority::Low, [&](std::size_t batch) {
            if (cancel.cancelled()) return;
            std::vector<Target> targets;
            std::vector<RecordPtr> same;
            const std::size_t end = std::min(wanted.size(), (batch + 1) * kStat);
            for (std::size_t i = batch * kStat; i < end; ++i) {
                const Stamp stamp = stamp_of(files.root / base::path_from_utf8(*wanted[i]));
                const auto old = before ? std::ranges::lower_bound(
                                              before->files, *wanted[i], {},
                                              [](const RecordPtr& file) -> const std::string& {
                                                  return file->path;
                                              })
                                        : std::vector<RecordPtr>::const_iterator{};
                if (before && old != before->files.end() && (*old)->path == *wanted[i] &&
                    (*old)->stamp == stamp)
                    same.push_back(*old);
                else
                    targets.push_back({*wanted[i], stamp});
            }
            const std::scoped_lock lock(mutex);
            std::ranges::move(targets, std::back_inserter(changed));
            std::ranges::move(same, std::back_inserter(kept));
        });
    if (cancel.cancelled()) return nullptr;
    if (before && changed.empty() && kept.size() == before->files.size()) return before;
    pool.parallel_for(
        (changed.size() + kBatch - 1) / kBatch, base::Priority::Low, [&](std::size_t batch) {
            if (cancel.cancelled()) return;
            const std::size_t begin = batch * kBatch;
            auto made =
                run(files.root,
                    std::span(changed).subspan(begin, std::min(kBatch, changed.size() - begin)),
                    grammar, cancel);
            const std::scoped_lock lock(mutex);
            std::ranges::move(made, std::back_inserter(kept));
        });
    if (cancel.cancelled()) return nullptr;
    std::ranges::sort(kept, {},
                      [](const RecordPtr& file) -> std::string_view { return file->path; });
    return std::make_shared<const Index>(std::move(kept));
}

std::vector<Place> find(const Index& index, std::string_view name) {
    std::vector<Place> out;
    for (const auto& file : index.files) {
        const auto& symbols = file->outline.symbols;
        for (std::uint32_t i = 0; i < symbols.size(); ++i)
            if (symbols[i].name_size == name.size() && file->outline.name(symbols[i]) == name)
                out.push_back({file, i});
    }
    std::ranges::stable_sort(out, std::greater<>{},
                             [](const Place& place) { return place.get().definition; });
    return out;
}

std::vector<Place> search(const Index& index, std::string_view query, std::size_t limit,
                          base::JobPool& pool) {
    struct Scored {
        int score = 0;
        Place place;
    };
    const auto better = [](const Scored& a, const Scored& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.place.name().size() != b.place.name().size())
            return a.place.name().size() < b.place.name().size();
        return std::pair(std::string_view(a.place.file->path), a.place.symbol) <
               std::pair(std::string_view(b.place.file->path), b.place.symbol);
    };
    const auto keep = [&](std::vector<Scored>& items) {
        const auto end = items.begin() + static_cast<std::ptrdiff_t>(std::min(limit, items.size()));
        std::partial_sort(items.begin(), end, items.end(), better);
        items.erase(end, items.end());
    };
    const std::size_t split = query.rfind("::");
    const std::string_view outer = split == std::string_view::npos ? "" : query.substr(0, split);
    const std::string_view name = split == std::string_view::npos ? query : query.substr(split + 2);
    std::vector<Scored> best;
    std::mutex mutex; // best を守る
    constexpr std::size_t kFiles = 256;
    pool.parallel_for(
        (index.files.size() + kFiles - 1) / kFiles, base::Priority::High, [&](std::size_t batch) {
            std::vector<Scored> found;
            const std::size_t end = std::min(index.files.size(), (batch + 1) * kFiles);
            for (std::size_t i = batch * kFiles; i < end; ++i) {
                const auto& file = index.files[i];
                const auto& symbols = file->outline.symbols;
                for (std::uint32_t at = 0; at < symbols.size(); ++at) {
                    const auto& symbol = symbols[at];
                    auto score = base::match_score(name, file->outline.name(symbol));
                    if (!score) continue;
                    if (!outer.empty()) {
                        const auto by_scope = base::match_score(outer, file->outline.scope(symbol));
                        if (!by_scope) continue;
                        *score += *by_scope;
                    }
                    // 中身のある定義を少し優先する。
                    found.push_back({*score * 2 + (symbol.definition ? 1 : 0), {file, at}});
                }
                if (found.size() > 4 * limit) keep(found);
            }
            const std::scoped_lock lock(mutex);
            std::ranges::move(found, std::back_inserter(best));
        });
    keep(best);
    std::vector<Place> out;
    for (auto& item : best) out.push_back(std::move(item.place));
    return out;
}

} // namespace velox::analysis
