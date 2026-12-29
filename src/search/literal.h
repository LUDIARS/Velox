// Domain: search
// 固定の文字列を AVX2 で探す。
#pragma once
#include <string>
#include <string_view>

namespace velox::search {

/// 探す文字列の中で珍しい 2 バイトを目印に、32 バイトずつ候補を絞る。
class Literal {
public:
    /// needle は空でないこと。match_case が false なら ASCII の大文字と小文字を区別しない。
    Literal(std::string needle, bool match_case);
    /// from 以降の最初の位置。無ければ npos。
    [[nodiscard]] std::size_t find(std::string_view bytes, std::size_t from) const noexcept;
    [[nodiscard]] const std::string& needle() const noexcept { return needle_; }

private:
    [[nodiscard]] bool matches(const char* at) const noexcept;

    std::string needle_; // 区別しないときは小文字にしたもの
    std::size_t first_ = 0;
    std::size_t second_ = 0; // 目印の位置
    bool match_case_ = true;
};

} // namespace velox::search
