// Domain: editing
// 2 つの本文の、行ごとの違い。
#pragma once
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace velox::editor {

/// 前の [old_begin, old_end) 行が、後の [new_begin, new_end) 行に替わった。行は 0 始まり。
struct LineChange {
    std::size_t old_begin = 0, old_end = 0;
    std::size_t new_begin = 0, new_end = 0;
    bool operator==(const LineChange&) const = default;
};

/// 改行ごとに分ける。改行はそれぞれの行の末尾に残す。返すビューは text を指す。
[[nodiscard]] std::vector<std::string_view> split_lines(std::string_view text);
/// 違う所を前から順に返す。違いが多すぎるときは、大きなまとまりのまま返すことがある。
[[nodiscard]] std::vector<LineChange> diff_lines(std::span<const std::string_view> before,
                                                 std::span<const std::string_view> after);

/// 本文の [begin, end) バイトを text に替える。
struct Splice {
    std::size_t begin = 0, end = 0;
    std::string text;
};
/// before から after への変更のうち chosen を、current に当てる。current は before
/// から別の変更をしたものでよい。同じ所が変わっていて当てられなければ空。すべてを 1
/// 回の置き換えにまとめる。
[[nodiscard]] std::optional<Splice> merge_changes(std::string_view before, std::string_view after,
                                                  std::span<const LineChange> chosen,
                                                  std::string_view current);

} // namespace velox::editor
