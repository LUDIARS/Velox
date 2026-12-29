// Domain: ui
#include "velox/ui/side_bar.h"

#include <algorithm>
#include <array>

namespace velox::ui {
namespace {

tela::Layout at(float x, float y, float width, float height, float padding) {
    tela::Layout layout;
    layout.positioned = true;
    layout.x = x;
    layout.y = y;
    layout.width = std::max(width, 0.0F);
    layout.height = height;
    layout.padding = padding;
    return layout;
}

} // namespace

Margins declare_side_bar(tela::Document& document, const SideBar& bar, const Extent& extent,
                         float width, const Margins& outside) {
    const float left = extent.width - width;
    const float inset = 4;
    const float row = extent.line * 1.4F;
    const float pad = (row - extent.line) / 2;
    const float head = row + 2 * inset;
    const float foot = 2 * row + 2 * inset;
    const float bottom = extent.height - outside.bottom;
    const auto button = [&](const std::string& id, std::string_view label, float right, float y,
                            const std::function<void()>& action) {
        const float wide = static_cast<float>(scene::cells_in(label)) * extent.cell + 2 * pad + 2;
        document.list_item("side." + id, std::string(label), {}, false, action,
                           at(right - wide, y, wide, row, pad));
        return right - wide - extent.cell * 0.5F;
    };

    document.panel("side.head", [] {}, at(left, outside.top, width, head, 0));
    const float top = outside.top + inset;
    float right = button("close", "×", extent.width - extent.cell, top, bar.close);
    right = button("restart", "新しい会話", right, top, bar.restart);
    document.text("side.title", "AI との会話", at(left + extent.cell, top, right - left, row, pad));

    const float start = bottom - foot;
    document.panel("side.foot", [] {}, at(left, start, width, foot, 0));
    right = bar.busy ? button("stop", "止める", extent.width - extent.cell, start + inset, bar.stop)
            : !bar.note.empty() ? button("drop", "渡さない", extent.width - extent.cell,
                                         start + inset, bar.drop_note)
                                : extent.width - extent.cell;
    document.text("side.note", bar.note,
                  at(left + extent.cell, start + inset, right - left - extent.cell, row, pad));
    document.text_field(
        std::string(SideBar::kInput), bar.input,
        {.placeholder = "聞きたいこと、してほしいこと (Enter で送る)",
         .secret = false,
         .on_change = bar.on_input,
         .on_submit = {}},
        at(left + extent.cell, start + inset + row, width - 2 * extent.cell, row, pad));
    return {.top = head, .bottom = foot};
}

} // namespace velox::ui
