// Domain: editing
// 編集中の 1 つの本文。今の版、選択、取り消しの履歴、保存した版を持つ。
#pragma once
#include "velox/text/text.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace velox::editor {

/// 選択。anchor から head まで。head がカーソル。
struct Selection {
    std::size_t anchor = 0;
    std::size_t head = 0;

    [[nodiscard]] static constexpr Selection caret(std::size_t at) noexcept { return {at, at}; }
    [[nodiscard]] constexpr std::size_t begin() const noexcept {
        return anchor < head ? anchor : head;
    }
    [[nodiscard]] constexpr std::size_t end() const noexcept {
        return anchor < head ? head : anchor;
    }
    [[nodiscard]] constexpr bool empty() const noexcept { return anchor == head; }
    bool operator==(const Selection&) const = default;
};

/// 前の版の [begin, old_end) が、次の版の [begin, new_end) になった。
struct Change {
    std::size_t begin = 0;
    std::size_t old_end = 0;
    std::size_t new_end = 0;
    bool operator==(const Change&) const = default;
};
/// first の次に second をした結果を 1 つにまとめる。
[[nodiscard]] Change merge(const Change& first, const Change& second) noexcept;
/// 変更の前の位置を、変更の後の位置に直す。
[[nodiscard]] std::size_t shifted(std::size_t at, const Change& change) noexcept;

/// 編集の種類。続けて行った同じ種類の編集は、取り消し 1 回にまとめる。
enum class EditKind : std::uint8_t { Typing, Backspace, Delete, Other };

/// Thread-safety: main-thread-only (text() で渡した版はどのスレッドで読んでもよい)
class Document {
public:
    Document() = default;
    explicit Document(text::Text text) : text_(std::move(text)), saved_(text_) {}

    [[nodiscard]] const text::Text& text() const noexcept { return text_; }
    [[nodiscard]] const Selection& selection() const noexcept { return selection_; }
    /// 中身が変わるたびに増える番号。裏の処理の結果が今の版のものかを確かめるのに使う。
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    /// 前の版から今の版への変更。version が 1 増えるごとに 1 つ。
    [[nodiscard]] const Change& last_change() const noexcept { return last_change_; }
    /// version の版から今の版までの変更を 1 つにまとめたもの。古すぎて分からなければ空。
    [[nodiscard]] std::optional<Change> changes_since(std::uint64_t version) const noexcept;
    [[nodiscard]] bool modified() const noexcept { return !text_.same_version(saved_); }

    /// 範囲を置き換え、カーソルをその末尾に置く。
    void edit(std::size_t begin, std::size_t end, std::string_view replacement,
              EditKind kind = EditKind::Other);
    void edit(std::size_t begin, std::size_t end, std::string_view replacement, EditKind kind,
              Selection after);
    void select(Selection selection) noexcept;
    /// 次の編集を、前の編集とまとめない。
    void break_undo_group() noexcept { grouping_ = false; }
    bool undo();
    bool redo();
    [[nodiscard]] bool can_undo() const noexcept { return !undo_.empty(); }
    [[nodiscard]] bool can_redo() const noexcept { return !redo_.empty(); }

    /// saved を保存済みの版とする。保存している間に編集された分は、未保存のまま残る。
    void mark_saved(const text::Text& saved) { saved_ = saved; }
    /// 行の数え上げが終わったので、今の版に改行の数を入れる。中身は変わらない。
    void adopt_counts();
    /// 同じ中身の別の置き場所へ付け替える。履歴も付け替える。
    void rebase(const std::shared_ptr<text::Storage>& storage);
    /// 全体を別の本文に替え、履歴を消す。外で変わったファイルの読み直しに使う。
    void reset(text::Text text);

private:
    struct Step {
        text::Text text; // この手順の前の版 (undo) または後の版 (redo)
        Selection selection;
        Change change; // 手順を順方向に行ったときの変更
    };
    void adopt(text::Text text, const Change& change);
    /// 履歴も含めたどの版も、同じ中身の別の版に替える。
    void replace_versions(const std::function<text::Text(const text::Text&)>& same_content);

    text::Text text_;
    text::Text saved_;
    Selection selection_;
    std::vector<Step> undo_;
    std::vector<Step> redo_;
    Change last_change_;
    std::array<Change, 64> recent_{}; // 版の番号を 64 で割った余りの所に、その版への変更
    std::uint64_t version_ = 1;
    EditKind group_kind_ = EditKind::Other;
    bool grouping_ = false;
};

} // namespace velox::editor
