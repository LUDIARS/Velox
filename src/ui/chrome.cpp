// Domain: ui
#include "velox/ui/chrome.h"

#include "velox/scene/scene.h"

#include <algorithm>
#include <cmath>

namespace velox::ui {
namespace {

float width_of(std::string_view text, const Extent& extent) {
    return static_cast<float>(scene::cells_in(text)) * extent.cell;
}

tela::Tone to_tela(Tone tone) noexcept {
    switch (tone) {
        case Tone::Good: return tela::Tone::good;
        case Tone::Warning: return tela::Tone::warning;
        case Tone::Bad: return tela::Tone::bad;
        default: return tela::Tone::neutral;
    }
}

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

/// 選んでいるタブが見えるように、左から詰めて置く。
void declare_tabs(tela::Document& document, const Chrome& chrome, const Extent& extent, float y,
                  float height) {
    const float pad = extent.cell * 1.5F;
    const float close = extent.cell * 3;
    std::vector<float> widths;
    float before = 0;
    float active_end = 0;
    for (const auto& tab : chrome.tabs) {
        const float width = std::clamp(width_of(tab.name, extent) + pad * 2 + close,
                                       extent.cell * 14, extent.cell * 36);
        widths.push_back(width);
        before += width;
        if (tab.active) active_end = before;
    }
    float x = std::min(0.0F, extent.width - active_end);
    const float text_pad = (height - extent.line) / 2;
    for (std::size_t i = 0; i < chrome.tabs.size(); ++i) {
        const auto& tab = chrome.tabs[i];
        const std::string id = "tab." + std::to_string(i);
        document.list_item(
            id, " " + tab.name, {}, tab.active, [choose = chrome.choose_tab, i] { choose(i); },
            at(x, y, widths[i], height, text_pad));
        // 保存していない印は、閉じる印の場所に出す。
        document.list_item(
            id + ".close", tab.modified ? "●" : "×", {}, false,
            [close_tab = chrome.close_tab, i] { close_tab(i); },
            at(x + widths[i] - close, y, close, height, text_pad));
        x += widths[i];
    }
}

/// 道具の帯。ボタンは list_item に押す所を任せ、絵を上に重ねる。
void declare_tools(tela::Document& document, const Chrome& chrome, const Extent& extent, float y,
                   float height) {
    document.panel("tools", [] {}, at(0, y, extent.width, height, 0));
    const float side = height - 4;
    const float inset = (side - kIconSide) / 2;
    float x = extent.cell * 0.5F;
    for (std::size_t i = 0; i < chrome.tools.size(); ++i) {
        const auto& tool = chrome.tools[i];
        const std::string id = "tool." + std::to_string(i);
        if (tool.separated) {
            tela::Drawing line;
            const auto& c = extent.border;
            line.rectangle({0, 0, 1, side - 4}, {c.r, c.g, c.b, c.a});
            document.canvas(id + ".line", std::move(line), at(x + 3, y + 4, 1, side - 4, 0));
            x += 8;
        }
        if (x + side > extent.width) return; // 狭いウィンドウでは、入る分だけ出す
        document.list_item(id, {}, {}, tool.on || tool.hot, tool.action,
                           at(x, y + 2, side, side, 0));
        tela::Drawing drawing;
        draw_icon(drawing, tool.icon, std::round(inset), std::round(inset), *chrome.theme);
        document.canvas(id + ".icon", std::move(drawing), at(x, y + 2, side, side, 0));
        x += side + 1;
    }
}

void declare_status(tela::Document& document, const Chrome& chrome, const Extent& extent,
                    float height) {
    const float y = extent.height - height;
    const float pad = (height - extent.line) / 2;
    const auto item = [&](const std::string& id, const StatusItem& status, float x, float width) {
        if (status.action)
            document.list_item(id, status.text, {}, false, status.action,
                               at(x, y, width, height, pad));
        else
            document.text(id, status.text, at(x, y, width, height, pad));
    };
    float right = extent.width - extent.cell;
    for (std::size_t i = chrome.right.size(); i-- > 0;) {
        const float width = width_of(chrome.right[i].text, extent) + 2 * pad + extent.cell;
        right -= width + extent.cell;
        item("status.right." + std::to_string(i), chrome.right[i], right, width);
    }
    float x = extent.cell;
    for (std::size_t i = 0; i < chrome.left.size() && x < right; ++i) {
        const float width =
            std::min(width_of(chrome.left[i].text, extent) + 2 * pad + extent.cell, right - x);
        item("status.left." + std::to_string(i), chrome.left[i], x, width);
        x += width + extent.cell;
    }
}

void declare_notice(tela::Document& document, const Notice& notice, const Extent& extent, float y,
                    float height) {
    const float pad = (height - extent.line) / 2;
    document.panel("notice", [] {}, at(0, y, extent.width, height, 0));
    float right = extent.width - extent.cell;
    for (std::size_t i = notice.buttons.size(); i-- > 0;) {
        const auto& button = notice.buttons[i];
        const float width = width_of(button.label, extent) + extent.cell * 3;
        right -= width;
        const float inset = 3;
        document.list_item("notice.button." + std::to_string(i), " " + button.label, {}, true,
                           button.action,
                           at(right, y + inset, width, height - 2 * inset, pad - inset));
        right -= extent.cell;
    }
    document.status("notice.text", notice.text, to_tela(notice.tone),
                    at(extent.cell, y, std::max(0.0F, right - extent.cell * 2), height, pad));
}

} // namespace

Margins declare_chrome(tela::Document& document, const Chrome& chrome, const Extent& extent) {
    const float tools = chrome.tools.empty() ? 0 : extent.line * 1.5F;
    const float tabs = chrome.show_tabs ? extent.line * 1.6F : 0;
    const float status = chrome.show_status ? extent.line * 1.3F : 0;
    const float notice = chrome.notice ? extent.line * 1.8F : 0;
    float top = chrome.above;
    if (!chrome.tools.empty()) declare_tools(document, chrome, extent, top, tools);
    top += tools;
    if (chrome.show_tabs) {
        document.panel("tabs", [] {}, at(0, top, extent.width, tabs, 0));
        declare_tabs(document, chrome, extent, top, tabs);
        top += tabs;
    }
    if (chrome.show_status) {
        document.panel("status", [] {}, at(0, extent.height - status, extent.width, status, 0));
        declare_status(document, chrome, extent, status);
    }
    if (chrome.notice)
        declare_notice(document, *chrome.notice, extent, extent.height - status - notice, notice);
    return {.top = top, .bottom = status + notice};
}

} // namespace velox::ui
