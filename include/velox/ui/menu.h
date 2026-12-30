// Domain: ui
// メニュー。上に並ぶ見出しから開くものと、右クリックで開くもの。
#pragma once
#include "velox/base/key.h"
#include "velox/ui/chrome.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace velox::ui {

struct MenuItem {
    std::string label;
    std::string detail; // 右端に出す。ショートカットなど
    bool on = false;    // 今それになっている印
    std::function<void()> action;
    bool separated = false; // この項目の上に線を引く
};

/// Thread-safety: main-thread-only
class Menu {
public:
    struct Heading {
        std::string label;
        base::Key key = base::Key::None; // Alt と一緒に押すと開く
    };
    /// fill は、開くたびに index 番目の見出しの中身を作る。
    void set_headings(std::vector<Heading> headings,
                      std::function<std::vector<MenuItem>(std::size_t)> fill);

    /// index 番目の見出しを開く。
    void open(std::size_t index);
    /// items を (x, y) に開く (論理ピクセル)。
    void open_at(std::vector<MenuItem> items, float x, float y);
    void close();
    [[nodiscard]] bool is_open() const noexcept { return open_; }

    /// 開いている間のキー。使ったら true。
    bool key(base::Key key);
    /// マウスが (x, y) に来た。見た目が変わったら true。
    bool hover(float x, float y);
    /// (x, y) が、開いているメニューか見出しの上か。
    [[nodiscard]] bool contains(float x, float y) const noexcept;
    /// Alt と一緒に押すとその見出しが開くキーなら、その番号。
    [[nodiscard]] std::optional<std::size_t> heading_of(base::Key key) const noexcept;

    /// 見出しの帯を置き、その高さを返す。
    float declare_headings(tela::Document& document, const Extent& extent);
    /// 開いているメニューを置く。ほかの部品より後に呼ぶと、手前に出る。
    void declare(tela::Document& document, const Extent& extent);

private:
    struct Box {
        float x = 0, y = 0, width = 0, height = 0;
        [[nodiscard]] bool has(float px, float py) const noexcept {
            return px >= x && py >= y && px < x + width && py < y + height;
        }
    };
    void accept(std::size_t index);
    void step(bool down);

    std::vector<Heading> headings_;
    std::function<std::vector<MenuItem>(std::size_t)> fill_;
    std::vector<MenuItem> items_;
    bool open_ = false;
    std::optional<std::size_t> heading_; // 開いている見出し。右クリックのものなら空
    std::optional<std::size_t> selected_; // キーかマウスで選んでいる項目
    float x_ = 0, y_ = 0;
    // 直前に置いた場所
    std::vector<Box> heading_boxes_;
    std::vector<Box> item_boxes_;
    Box popup_;
};

} // namespace velox::ui
