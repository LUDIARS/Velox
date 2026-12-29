// Domain: analysis
// Canalis の 3 段 (取得、整形、保存) としての、記号の取り出し。
#pragma once
#include "velox/analysis/index.h"

#include <canalis/core/pipeline.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace velox::analysis {

/// 取得: config の paths のファイルを読む。文字でないファイルは飛ばす。
class FileSource final : public canalis::core::JsonSource {
public:
    explicit FileSource(std::filesystem::path root) : root_(std::move(root)) {}
    [[nodiscard]] std::string_view name() const override { return "project-files"; }
    std::vector<canalis::core::RawRecord> crawl(const canalis::Json& config) override;

private:
    std::filesystem::path root_;
};

/// 整形: 定義を節、取り込みと「どこで定義しているか」を辺とする kg のまとまりにする。
class SymbolTransform final : public canalis::core::Transform {
public:
    SymbolTransform(const GrammarFor& grammar, const base::CancelFlag& cancel)
        : grammar_(grammar), cancel_(cancel) {}
    [[nodiscard]] std::string_view name() const override { return "symbols"; }
    std::vector<canalis::core::SinkBatch> run(
        const std::vector<canalis::core::RawRecord>& records) override;

private:
    const GrammarFor& grammar_;
    const base::CancelFlag& cancel_;
};

/// 保存: kg のまとまりを、メモリの索引に入れる形に直して out に足す。
class RecordSink final : public canalis::core::Sink {
public:
    explicit RecordSink(std::vector<RecordPtr>& out) : out_(out) {}
    [[nodiscard]] std::string_view name() const override { return "velox-index"; }
    [[nodiscard]] std::string_view accepts() const override { return canalis::core::kKindKg; }
    void write_batch(const canalis::core::SinkBatch& batch) override;

private:
    std::vector<RecordPtr>& out_;
};

} // namespace velox::analysis
