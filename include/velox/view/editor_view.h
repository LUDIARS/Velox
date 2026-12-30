// Domain: view
// 本文の画面。見えている段だけを Scene に並べ、画面の位置と本文の位置を行き来する。
#pragma once
#include "velox/layout/rows.h"
#include "velox/scene/scene.h"
#include "velox/session/file_session.h"
#include "velox/settings/theme.h"
#include "velox/syntax/token.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace velox::view {

/// 文字の升目。すべて物理ピクセル。
struct Metrics {
    float cell = 8;      // 半角 1 桁の幅
    float line = 21;     // 1 段の高さ
    float baseline = 15; // 段の上端からベースラインまで
    float size = 14;     // 文字の大きさ
    float scale = 1;     // 線の太さなどに掛ける、表示の倍率
};

struct Style {
    const settings::Theme* theme = nullptr; // null にしない
    Metrics metrics;
    bool line_numbers = true;
    bool relative_numbers = false; // カーソルの行からの差を出す
    bool show_ruler = true;
    bool current_line = true; // カーソルの段に色を敷く
    bool underline = false;   // カーソルの段に下線を引く
    bool marks = false; // 改行、タブ、全角の空白、ファイルの終わりの記号
    bool fine_ruler = false; // 1 桁ごとの目盛りと、行番号の右の境の線
    bool scrollbar = true;
    std::vector<int> rulers;
    bool wrap = false;
    int tab_width = 4;
};

/// IME で変換中の文字。本文にはまだ入っていない。
struct Preedit {
    struct Clause {
        std::size_t begin = 0, end = 0; // バイト位置
        bool selected = false;
    };
    std::string text;
    std::size_t caret = 0;
    std::vector<Clause> clauses;
};

/// 本文の上に付ける印。検索の一致に使う。
struct Mark {
    std::size_t begin = 0, end = 0;
    bool current = false;
};
/// 行の全体に敷く色。差分に使う。
struct Band {
    enum class Kind : std::uint8_t { None, Added, Removed };
    std::size_t begin = 0, end = 0; // 位置の順で、重ならない
    Kind kind = Kind::None;
};
/// カーソルの所に薄く出す、まだ本文に無い文字。
struct Ghost {
    std::string text;
    explicit operator bool() const noexcept { return !text.empty(); }
};
/// 本文に重ねて描くもの。
struct Decoration {
    std::vector<Mark> marks;          // 位置の順
    std::vector<syntax::Span> colors; // 文字の色。位置の順で、重ならない
    std::vector<Band> bands;
    Ghost ghost;
    std::vector<float> ticks; // スクロールバーに出す印の位置 (本文の中の割合)
};

/// Thread-safety: main-thread-only
class EditorView {
public:
    /// area に収まる段と桁を決め、file の見える範囲を合わせる。draw と hit の前に呼ぶ。
    void arrange(const scene::Rect& area, const Style& style, session::FileSession& file);
    void draw(scene::Scene& scene, const Style& style, const session::FileSession& file,
              const Preedit& preedit, const Decoration& decoration, bool show_caret);
    /// 見えている本文の範囲。arrange の後に使う。
    [[nodiscard]] std::pair<std::size_t, std::size_t> visible_range(
        const session::FileSession& file) const;

    [[nodiscard]] const scene::Rect& text_area() const noexcept { return text_; }
    [[nodiscard]] const scene::Rect& scrollbar_area() const noexcept { return scrollbar_; }
    [[nodiscard]] const scene::Rect& gutter_area() const noexcept { return gutter_; }
    /// 画面の位置に最も近い本文の位置。
    [[nodiscard]] std::size_t hit(const Style& style, const session::FileSession& file, float x,
                                  float y) const;
    /// 直前の draw でのカーソルの場所。見えていなければ、本文の範囲の中の近い所。
    [[nodiscard]] const scene::Rect& caret_area() const noexcept { return caret_; }

    /// スクロールバーのつまみ。
    [[nodiscard]] scene::Rect thumb(const session::FileSession& file) const;
    /// つまみの上端を y に動かしたときの、本文の中の割合。
    [[nodiscard]] double fraction_at(const session::FileSession& file, float y) const;

private:
    void draw_ruler(scene::Scene& scene, const Style& style, int left, int caret_column) const;
    void draw_numbers(scene::Scene& scene, const Style& style, const session::FileSession& file,
                      const text::Text& text, std::size_t caret,
                      std::optional<std::size_t> caret_row);
    void draw_ghost(scene::Scene& scene, const Style& style, std::string_view text, float x,
                    float y, float left) const;
    void draw_marks(scene::Scene& scene, const Style& style, const layout::Row& row, float y,
                    int left) const;
    void draw_row(scene::Scene& scene, const Style& style, const text::Text& text,
                  const layout::Row& row, float y, const layout::Options& options, int left,
                  std::span<const syntax::Span> colors);

    scene::Rect area_, ruler_, gutter_, text_, scrollbar_, caret_;
    std::size_t visible_bytes_ = 1;
    std::vector<layout::Row> rows_;
    std::vector<layout::Glyph> glyphs_;
};

} // namespace velox::view
