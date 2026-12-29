// Domain: search
// 検索の式。固定の文字列は AVX2 で、正規表現は RE2 で、RE2 に無い書き方は PCRE2 で探す。
#pragma once
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::search {

struct Query {
    std::string text;
    bool regex = false;
    bool match_case = false;
    bool whole_word = false;
    bool operator==(const Query&) const = default;
};

/// 式の誤り。画面にそのまま出せる文と、分かればその位置。
struct PatternError {
    std::string message;
    std::optional<std::size_t> offset; // Query::text のバイト位置
};

struct Match {
    std::size_t begin = 0;
    std::size_t end = 0;
    bool operator==(const Match&) const = default;
};

/// Thread-safety: thread-safe (作ったあとは変わらない)
class Pattern {
public:
    [[nodiscard]] static std::expected<Pattern, PatternError> compile(const Query& query);
    ~Pattern();
    Pattern(Pattern&&) noexcept;
    Pattern& operator=(Pattern&&) noexcept;
    Pattern(const Pattern&);
    Pattern& operator=(const Pattern&);

    /// from 以降の最初の一致。bytes は行の始まりから始まり、行の終わりで終わること。
    /// 固定の文字列のほかは、改行をまたいで一致しない。空の一致は返さない。
    [[nodiscard]] std::optional<Match> find(std::string_view bytes, std::size_t from) const;
    /// 一致した部分を置き換える文字列。regex なら $1 や $0 を、その部分の中身に直す。
    [[nodiscard]] std::string expand(std::string_view bytes, const Match& match,
                                     std::string_view replacement) const;

    /// 一致が改行をまたぎ得るなら、その最大の長さ。またがなければ 0。
    [[nodiscard]] std::size_t spans_lines() const noexcept;
    /// 使っている仕組みの名前 (テストと診断のため)。
    [[nodiscard]] std::string_view engine() const noexcept;

    struct Impl;

private:
    explicit Pattern(std::shared_ptr<const Impl> impl);
    std::shared_ptr<const Impl> impl_;
};

} // namespace velox::search
