// Domain: text-buffer
// 断片 (ピース)
// が指すバイト列の持ち主。元の中身と、書き足した中身を、アドレスを変えずに生かし続ける。
#pragma once
#include "velox/text/line_index.h"
#include "velox/text/mapped_file.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace velox::text {

/// Thread-safety: append と set_index は UI
/// スレッドだけ。渡したビューとインデックスはどのスレッドから読んでもよい。
class Storage {
public:
    /// 書き足した中身の 1 断片の上限。断片の中の改行探しがこの長さで済む。
    static constexpr std::size_t kMaxPiece = 65536;

    Storage() = default;
    explicit Storage(MappedFile file) : original_(std::move(file)) {}
    explicit Storage(std::string bytes) : original_(std::move(bytes)) {}
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;

    [[nodiscard]] std::string_view original() const noexcept;
    /// 元の中身の行を数える。どのスレッドから呼んでもよい。
    [[nodiscard]] LineIndex count_lines(base::JobPool& pool, const base::CancelFlag& cancel) const;
    /// 元の中身の写し。どのスレッドから呼んでもよい。
    [[nodiscard]] std::string copy_original(base::JobPool& pool) const;
    [[nodiscard]] bool mapped() const noexcept {
        return std::holds_alternative<MappedFile>(original_);
    }
    [[nodiscard]] bool owns(const char* at) const noexcept;

    /// 書き足して、置いた場所を返す。長さは kMaxPiece
    /// 以下。前回の続きに置けたときは、アドレスも続く。
    [[nodiscard]] std::string_view append(std::string_view bytes);

    /// 元の中身の行インデックス。できるまでは空。
    [[nodiscard]] const LineIndex& index() const noexcept;
    void set_index(LineIndex index);
    /// 木の釣り合いを取るための乱数。毎回同じ列になる。
    [[nodiscard]] std::uint32_t next_priority() noexcept;

private:
    static constexpr std::size_t kBlock = 1 << 20;

    std::variant<std::string, MappedFile> original_;
    std::vector<std::unique_ptr<char[]>> blocks_;
    std::size_t used_ = kBlock; // 最後のブロックの使った長さ
    LineIndex index_;
    std::atomic<bool> indexed_ = false;
    std::uint32_t random_ = 0x9E3779B9;
};

} // namespace velox::text
