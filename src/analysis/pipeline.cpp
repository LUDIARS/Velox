// Domain: analysis
#include "pipeline.h"

#include "velox/base/wide.h"

#include <canalis/base/json.hpp>
#include <canalis/base/time.hpp>

#include <array>
#include <utility>

namespace velox::analysis {
namespace {

using canalis::Json;
using canalis::core::RawRecord;
using syntax::SymbolKind;

/// 節の種類の名前。グラフのデータベースへそのまま書けるように、英字だけにする。
constexpr std::array<std::pair<SymbolKind, std::string_view>, 7> kLabels{{
    {SymbolKind::Function, "Function"},
    {SymbolKind::Type, "Type"},
    {SymbolKind::Variable, "Variable"},
    {SymbolKind::Constant, "Constant"},
    {SymbolKind::Macro, "Macro"},
    {SymbolKind::Namespace, "Namespace"},
    {SymbolKind::Field, "Field"},
}};
std::string label_of(SymbolKind kind) {
    for (const auto& [value, label] : kLabels)
        if (value == kind) return std::string(label);
    return "Function";
}
SymbolKind kind_of(std::string_view label) {
    for (const auto& [value, name] : kLabels)
        if (name == label) return value;
    return SymbolKind::Function;
}

Json end_of(std::string_view label, const std::string& key) {
    return {{"label", label}, {"key", key}};
}

} // namespace

std::vector<RawRecord> FileSource::crawl(const Json& config) {
    std::vector<RawRecord> out;
    const std::string now = canalis::time::now_iso();
    for (const auto& item : canalis::json_array(config, "files")) {
        const std::string path = canalis::json_string(item, "path");
        auto text = project::read_text(root_ / base::path_from_utf8(path), kLargestFile);
        out.push_back({.source = "project",
                       .source_id = path,
                       .fetched_at = now,
                       .url = std::nullopt,
                       .title = std::nullopt,
                       .text = std::move(text),
                       .raw = item,
                       .meta = std::nullopt});
    }
    return out;
}

std::vector<canalis::core::SinkBatch> SymbolTransform::run(const std::vector<RawRecord>& records) {
    Json nodes = Json::array();
    Json edges = Json::array();
    for (const auto& record : records) {
        const std::string& path = record.source_id;
        nodes.push_back({{"label", "File"}, {"key", path}, {"props", record.raw}});
        const syntax::Grammar* const grammar = record.text ? grammar_(path) : nullptr;
        if (grammar == nullptr || cancel_.cancelled()) continue;
        const auto outline =
            syntax::outline(*grammar, text::Text::from_string(*record.text), cancel_);
        for (const auto& symbol : outline.symbols) {
            const std::string label = label_of(symbol.kind);
            const std::string key =
                path + "#" + std::to_string(symbol.line) + ":" + std::to_string(symbol.column);
            nodes.push_back({{"label", label},
                             {"key", key},
                             {"props",
                              {{"name", outline.name(symbol)},
                               {"scope", outline.scope(symbol)},
                               {"line", symbol.line},
                               {"column", symbol.column},
                               {"definition", symbol.definition}}}});
            edges.push_back(
                {{"label", "DEFINES"}, {"from", end_of("File", path)}, {"to", end_of(label, key)}});
        }
        for (const auto& target : outline.includes)
            edges.push_back({{"label", "INCLUDES"},
                             {"from", end_of("File", path)},
                             {"to", end_of("Header", target)}});
    }
    std::vector<canalis::core::SinkBatch> out;
    out.push_back({{"kind", canalis::core::kKindKg},
                   {"nodes", std::move(nodes)},
                   {"edges", std::move(edges)}});
    return out;
}

void RecordSink::write_batch(const canalis::core::SinkBatch& batch) {
    // 1 つのファイルの節は、ファイルの節のすぐ後ろに続く。
    std::vector<std::shared_ptr<FileRecord>> records;
    for (const auto& node : canalis::json_array(batch, "nodes")) {
        const std::string label = canalis::json_string(node, "label");
        const Json& props = canalis::json_object(node, "props");
        if (label == "File") {
            auto record = std::make_shared<FileRecord>();
            record->path = canalis::json_string(node, "key");
            record->stamp = {.modified = canalis::json_int(props, "modified"),
                             .size = static_cast<std::uint64_t>(canalis::json_int(props, "size"))};
            records.push_back(std::move(record));
        } else if (!records.empty()) {
            records.back()->outline.add(
                canalis::json_string(props, "scope"), canalis::json_string(props, "name"),
                {.line = static_cast<std::uint32_t>(canalis::json_int(props, "line")),
                 .column = static_cast<std::uint32_t>(canalis::json_int(props, "column")),
                 .kind = kind_of(label),
                 .definition = canalis::json_bool(props, "definition", true)});
        }
    }
    auto record = records.begin();
    for (const auto& edge : canalis::json_array(batch, "edges")) {
        if (canalis::json_string(edge, "label") != "INCLUDES") continue;
        const std::string from = canalis::json_string(canalis::json_object(edge, "from"), "key");
        while (record != records.end() && (*record)->path != from) ++record;
        if (record == records.end()) break;
        (*record)->outline.includes.push_back(
            canalis::json_string(canalis::json_object(edge, "to"), "key"));
    }
    out_.insert(out_.end(), std::make_move_iterator(records.begin()),
                std::make_move_iterator(records.end()));
}

} // namespace velox::analysis
