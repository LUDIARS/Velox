// Domain: analysis
// 索引をディスクに残す。Canalis の raw の保存 (JSONL) を使う。
#include "velox/analysis/index.h"
#include "velox/base/log.h"
#include "velox/base/wide.h"

#include <canalis/base/json.hpp>
#include <canalis/base/time.hpp>
#include <canalis/save/raw_writer.hpp>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <optional>
#include <system_error>
#include <utility>

namespace velox::analysis {
namespace {

using canalis::Json;
using canalis::core::RawRecord;

constexpr std::string_view kFormat = "velox-symbols/1"; // 形を変えたら番号を上げる
constexpr std::size_t kParts = 16;

std::string part_name(std::size_t part) {
    std::string name = std::to_string(part);
    return "part-" + std::string(2 - std::min<std::size_t>(name.size(), 2), '0') + name;
}

RawRecord to_record(const FileRecord& file, const std::string& now) {
    Json symbols = Json::array();
    for (const auto& symbol : file.outline.symbols)
        symbols.push_back(Json::array({static_cast<int>(symbol.kind), file.outline.scope(symbol),
                                       file.outline.name(symbol), symbol.line, symbol.column,
                                       symbol.definition}));
    return {.source = std::string(kFormat),
            .source_id = file.path,
            .fetched_at = now,
            .url = std::nullopt,
            .title = std::nullopt,
            .text = std::nullopt,
            .raw = {{"modified", file.stamp.modified},
                    {"size", file.stamp.size},
                    {"symbols", std::move(symbols)},
                    {"includes", file.outline.includes}},
            .meta = std::nullopt};
}

RecordPtr from_record(const RawRecord& record) {
    if (record.source != kFormat || !record.raw.is_object()) return nullptr;
    auto file = std::make_shared<FileRecord>();
    file->path = record.source_id;
    file->stamp = {.modified = canalis::json_int(record.raw, "modified"),
                   .size = static_cast<std::uint64_t>(canalis::json_int(record.raw, "size"))};
    for (const auto& item : canalis::json_array(record.raw, "symbols")) {
        if (!item.is_array() || item.size() != 6 || !item[0].is_number_integer() ||
            !item[1].is_string() || !item[2].is_string() || !item[3].is_number_integer() ||
            !item[4].is_number_integer() || !item[5].is_boolean())
            return nullptr;
        const int kind = item[0].get<int>();
        if (kind < 0 || kind > static_cast<int>(syntax::SymbolKind::Field)) return nullptr;
        file->outline.add(item[1].get_ref<const std::string&>(),
                          item[2].get_ref<const std::string&>(),
                          {.line = item[3].get<std::uint32_t>(),
                           .column = item[4].get<std::uint32_t>(),
                           .kind = static_cast<syntax::SymbolKind>(kind),
                           .definition = item[5].get<bool>()});
    }
    for (const auto& item : canalis::json_array(record.raw, "includes"))
        if (item.is_string()) file->outline.includes.push_back(item.get<std::string>());
    return file;
}

std::filesystem::path cache_root() {
#ifdef _WIN32
    return base::environment_path("LOCALAPPDATA").value_or(".") / "Velox" / "index";
#else
    const auto home = base::environment_path("HOME").value_or(".");
    return base::environment_path("XDG_CACHE_HOME").value_or(home / ".cache") / "velox" / "index";
#endif
}

} // namespace

std::filesystem::path cache_folder(const std::filesystem::path& root) {
    // フォルダーの名前は、根の場所の FNV-1a。
    std::uint64_t hash = 0xcbf29ce484222325;
    for (const char c : base::path_to_utf8(root.lexically_normal())) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3;
    }
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string name;
    for (int shift = 60; shift >= 0; shift -= 4) name += kDigits[(hash >> shift) & 15U];
    return cache_root() / name;
}

std::expected<void, std::string> save(const Index& index, const std::filesystem::path& folder,
                                      base::JobPool& pool) {
    const std::string now = canalis::time::now_iso();
    const std::string where = base::path_to_utf8(folder);
    std::mutex mutex; // failure を守る
    std::optional<std::string> failure;
    pool.parallel_for(kParts, base::Priority::Low, [&](std::size_t part) {
        std::vector<RawRecord> records;
        const std::size_t end = index.files.size() * (part + 1) / kParts;
        for (std::size_t i = index.files.size() * part / kParts; i < end; ++i)
            records.push_back(to_record(*index.files[i], now));
        try {
            static_cast<void>(canalis::save::JsonlRawSink({.dir = where, .stamp = part_name(part)})
                                  .write(records));
        } catch (const std::exception& error) {
            const std::scoped_lock lock(mutex);
            failure = error.what();
        }
    });
    if (failure) return std::unexpected(*failure);
    return {};
}

IndexPtr load(const std::filesystem::path& folder, base::JobPool& pool) {
    std::vector<RecordPtr> files;
    std::mutex mutex; // files を守る
    pool.parallel_for(kParts, base::Priority::Low, [&](std::size_t part) {
        const auto path = folder / (part_name(part) + ".jsonl");
        std::error_code error;
        if (!std::filesystem::exists(path, error)) return;
        std::vector<RecordPtr> read;
        try {
            for (const auto& record :
                 canalis::save::load_raw_records_from_file(base::path_to_utf8(path)))
                if (auto file = from_record(record)) read.push_back(std::move(file));
        } catch (const std::exception& failure) {
            // 壊れていたら作り直すだけなので、記録して続ける。
            base::log_error(std::string("索引を読めません: ") + failure.what());
        }
        const std::scoped_lock lock(mutex);
        std::ranges::move(read, std::back_inserter(files));
    });
    std::ranges::sort(files, {},
                      [](const RecordPtr& file) -> std::string_view { return file->path; });
    // 書き直しの途中で終わると、同じファイルが 2 か所にあることがある。
    const auto same = std::ranges::unique(
        files, {}, [](const RecordPtr& file) -> std::string_view { return file->path; });
    files.erase(same.begin(), same.end());
    return std::make_shared<const Index>(std::move(files));
}

} // namespace velox::analysis
