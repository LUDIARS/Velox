// Domain: ui
#include "velox/ui/find_bar.h"

#include <algorithm>
#include <array>
#include <utility>

namespace velox::ui {
namespace {

tela::Layout at(float x, float y, float width, float height, float padding) {
    tela::Layout layout;
    layout.positioned = true;
    layout.x = x;
    layout.y = y;
    layout.width = width;
    layout.height = height;
    layout.padding = padding;
    return layout;
}

} // namespace

float declare_find_bar(tela::Document& document, const FindBar& bar, const Extent& extent,
                       float y) {
    const float inset = 4;
    const float field = extent.line * 1.4F;
    const float row = field + inset;
    const float height = (bar.replacing ? 2 : 1) * row + inset;
    const float pad = (field - extent.line) / 2;
    document.panel("find", [] {}, at(0, y, extent.width, height, 0));

    struct Button {
        std::string id, label;
        bool on = false;
        std::function<void()> action;
    };
    // 右から左へ並べ、残った幅を入力欄に使う。
    const auto place_buttons = [&](float top, const auto& buttons) {
        float right = extent.width - extent.cell;
        for (std::size_t i = buttons.size(); i-- > 0;) {
            const float width =
                static_cast<float>(scene::cells_in(buttons[i].label)) * extent.cell + 2 * pad + 2;
            right -= width;
            document.list_item("find." + buttons[i].id, buttons[i].label, {}, buttons[i].on,
                               buttons[i].action, at(right, top, width, field, pad));
            right -= extent.cell * 0.5F;
        }
        return right;
    };
    const float top = y + inset;
    const std::array first{
        Button{"case", "Aa", bar.match_case, bar.toggle_case},
        Button{"word", "単語", bar.whole_word, bar.toggle_word},
        Button{"regex", ".*", bar.regex, bar.toggle_regex},
        Button{"suggest", "候補", false, bar.suggest},
        Button{"previous", "↑", false, bar.previous},
        Button{"next", "↓", false, bar.next},
        Button{"close", "×", false, bar.close},
    };
    const float right = place_buttons(top, first);
    const float left = extent.cell;
    // 置換のボタンが並ぶ幅も考えて、2 つの入力欄の幅をそろえる。
    const float width = std::clamp((right - left) * 0.6F, extent.cell * 12, extent.cell * 80);
    document.text_field(std::string(FindBar::kQuery), bar.query,
                        {.placeholder = "このファイルから探す",
                         .secret = false,
                         .on_change = bar.on_query,
                         .on_submit = {}},
                        at(left, top, width, field, pad));
    const float status_x = left + width + extent.cell;
    if (right > status_x + extent.cell * 4) {
        if (bar.failed)
            document.status("find.status", bar.status, tela::Tone::bad,
                            at(status_x, top, right - status_x, field, pad));
        else
            document.text("find.status", bar.status,
                          at(status_x, top, right - status_x, field, pad));
    }
    if (bar.replacing) {
        const std::array second{
            Button{"replace_one", "置換", false, bar.replace_one},
            Button{"replace_all", "すべて置換", false, bar.replace_all},
        };
        place_buttons(top + row, second);
        document.text_field(std::string(FindBar::kReplacement), bar.replacement,
                            {.placeholder = bar.regex ? "置き換える文字 ($1 は 1 番目の ( ) の中身)"
                                                      : "置き換える文字",
                             .secret = false,
                             .on_change = bar.on_replacement,
                             .on_submit = {}},
                            at(left, top + row, width, field, pad));
    }
    return height;
}

} // namespace velox::ui
