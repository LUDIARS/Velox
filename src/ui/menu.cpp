// Domain: ui
#include "velox/ui/menu.h"

#include <algorithm>
#include <cmath>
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

void Menu::set_headings(std::vector<Heading> headings,
                        std::function<std::vector<MenuItem>(std::size_t)> fill) {
    headings_ = std::move(headings);
    fill_ = std::move(fill);
}

void Menu::open(std::size_t index) {
    if (index >= headings_.size()) return;
    heading_ = index;
    items_ = fill_(index);
    selected_.reset();
    open_ = !items_.empty();
}

void Menu::open_at(std::vector<MenuItem> items, float x, float y) {
    heading_.reset();
    items_ = std::move(items);
    selected_.reset();
    x_ = x;
    y_ = y;
    open_ = !items_.empty();
}

void Menu::close() {
    open_ = false;
    heading_.reset();
    selected_.reset();
    items_.clear();
    item_boxes_.clear();
    popup_ = {};
}

void Menu::accept(std::size_t index) {
    if (index >= items_.size()) return;
    const auto action = std::move(items_[index].action);
    close();
    if (action) action();
}

void Menu::step(int by) {
    const auto count = static_cast<int>(items_.size());
    const int from = selected_ ? static_cast<int>(*selected_) : (by > 0 ? -1 : count);
    selected_ = static_cast<std::size_t>((from + by + count) % count);
}

bool Menu::key(base::Key key) {
    if (!open_) return false;
    const auto turn = [this](std::size_t by) {
        if (!heading_) return;
        open((*heading_ + by) % headings_.size());
        selected_ = 0;
    };
    switch (key) {
        case base::Key::Escape:
        case base::Key::F10: close(); break;
        case base::Key::Enter:
            if (selected_) accept(*selected_);
            break;
        case base::Key::Up: step(-1); break;
        case base::Key::Down: step(1); break;
        case base::Key::Home: selected_ = 0; break;
        case base::Key::End: selected_ = items_.size() - 1; break;
        case base::Key::Left: turn(headings_.size() - 1); break;
        case base::Key::Right: turn(1); break;
        default: break;
    }
    return true;
}

bool Menu::hover(float x, float y) {
    if (!open_) return false;
    for (std::size_t i = 0; i < item_boxes_.size(); ++i)
        if (item_boxes_[i].has(x, y)) return std::exchange(selected_, i) != i;
    // 見出しから開いているときは、隣の見出しに来ただけで開き替える。
    for (std::size_t i = 0; heading_ && i < heading_boxes_.size(); ++i)
        if (heading_boxes_[i].has(x, y) && heading_ != i) {
            open(i);
            return true;
        }
    return false;
}

bool Menu::contains(float x, float y) const noexcept {
    return popup_.has(x, y) ||
           std::ranges::any_of(heading_boxes_, [&](const Box& box) { return box.has(x, y); });
}

std::optional<std::size_t> Menu::heading_of(base::Key key) const noexcept {
    const auto found = std::ranges::find(headings_, key, &Heading::key);
    if (key == base::Key::None || found == headings_.end()) return std::nullopt;
    return static_cast<std::size_t>(found - headings_.begin());
}

float Menu::declare_headings(tela::Document& document, const Extent& extent) {
    const float height = extent.line * 1.3F;
    document.panel("menu", [] {}, at(0, 0, extent.width, height, 0));
    heading_boxes_.clear();
    float x = extent.cell * 0.5F;
    for (std::size_t i = 0; i < headings_.size(); ++i) {
        const float width =
            static_cast<float>(scene::cells_in(headings_[i].label) + 2) * extent.cell;
        heading_boxes_.push_back({x, 0, width, height});
        document.list_item(
            "menu.heading." + std::to_string(i), " " + headings_[i].label, {},
            open_ && heading_ == i,
            [this, i] {
                if (open_ && heading_ == i)
                    close();
                else
                    open(i);
            },
            at(x, 0, width, height, (height - extent.line) / 2));
        x += width;
    }
    return height;
}

void Menu::declare(tela::Document& document, const Extent& extent) {
    if (!open_) return;
    int label = 0;
    int detail = 0;
    float height = 0;
    const float row = extent.line * 1.25F;
    const float gap = extent.line * 0.4F;
    for (const auto& item : items_) {
        label = std::max(label, scene::cells_in(item.label));
        detail = std::max(detail, scene::cells_in(item.detail));
        height += row + (item.separated ? gap : 0);
    }
    const float inset = 4;
    height += 2 * inset;
    const float width =
        std::min(static_cast<float>(label + detail + 8) * extent.cell, extent.width);
    float x = x_;
    float y = y_;
    if (heading_ && *heading_ < heading_boxes_.size()) {
        x = heading_boxes_[*heading_].x;
        y = heading_boxes_[*heading_].height;
    }
    // ウィンドウからはみ出すときは、中へ戻す。
    x = std::clamp(x, 0.0F, std::max(0.0F, extent.width - width - 1));
    y = std::clamp(y, 0.0F, std::max(0.0F, extent.height - height - 1));
    popup_ = {x, y, width, height};
    tela::Drawing frame;
    const tela::Color border{extent.border.r, extent.border.g, extent.border.b, extent.border.a};
    frame.rectangle({0, 0, width + 2, height + 2}, border);
    document.canvas("menu.frame", std::move(frame), at(x - 1, y - 1, width + 2, height + 2, 0));
    document.panel("menu.popup", [] {}, at(x, y, width, height, 0));
    item_boxes_.clear();
    float top = y + inset;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        const std::string id = "menu.item." + std::to_string(i);
        if (item.separated) {
            tela::Drawing line;
            line.rectangle({0, 0, width - 2 * inset, 1}, border);
            document.canvas(id + ".line", std::move(line),
                            at(x + inset, top + std::round(gap / 2), width - 2 * inset, 1, 0));
            top += gap;
        }
        item_boxes_.push_back({x, top, width, row});
        document.list_item(
            id, (item.on ? " ● " : "   ") + item.label, item.detail + " ", selected_ == i,
            [this, i] { accept(i); }, at(x, top, width, row, (row - extent.line) / 2));
        top += row;
    }
}

} // namespace velox::ui
