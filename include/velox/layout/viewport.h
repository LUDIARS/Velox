// Domain: layout
// 画面に見えている範囲。位置は行番号ではなく先頭の段のバイト位置で持つので、行の数え上げを待たない。
#pragma once
#include "velox/layout/rows.h"
#include "velox/text/text.h"

#include <cstddef>
#include <vector>

namespace velox::layout {

/// Thread-safety: main-thread-only
class Viewport {
public:
    /// rows は全部見える段の数。末尾の欠けた段は含めない。
    void resize(int columns, int rows) noexcept;
    void set_tab_width(int width) noexcept { options_.tab_width = width; }
    void set_wrap(bool wrap) noexcept;

    [[nodiscard]] const Options& options() const noexcept { return options_; }
    [[nodiscard]] int row_count() const noexcept { return rows_; }
    [[nodiscard]] std::size_t top() const noexcept { return top_; }
    /// 先頭の段が上に隠れている割合。0 以上 1 未満。
    [[nodiscard]] double hidden() const noexcept { return hidden_; }
    [[nodiscard]] int left() const noexcept { return left_; }

    /// 見えている段。末尾の欠けた段も含む。
    void visible(const text::Text& text, std::vector<Row>& out) const;
    /// rows 段だけ下へ (負なら上へ) 動かす。1 段未満も動かせる。
    void scroll(const text::Text& text, double rows);
    void scroll_columns(int columns) noexcept;
    /// offset が見えるように、必要な分だけ動かす。
    void reveal(const text::Text& text, std::size_t offset);
    /// offset の段が画面の中ほどに来るようにする。
    void center(const text::Text& text, std::size_t offset);
    /// 全体のうち fraction (0〜1) の位置へ動かす。スクロールバー用。
    void jump(const text::Text& text, double fraction);
    /// 本文や幅が変わったあと、先頭の位置を段の始まりに合わせ直す。
    void settle(const text::Text& text, std::size_t top);

private:
    [[nodiscard]] Row back(const text::Text& text, Row row, int count) const;

    Options options_;
    int rows_ = 24;
    std::size_t top_ = 0;
    double hidden_ = 0;
    int left_ = 0;
};

} // namespace velox::layout
