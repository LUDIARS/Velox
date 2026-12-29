// Domain: rendering
#include "velox/scene/scene.h"

#include "velox/base/unicode.h"

#include <lorica/contracts.hpp>

#include <algorithm>

namespace velox::scene {

Rect intersect(const Rect& a, const Rect& b) noexcept {
    const float left = std::max(a.x, b.x);
    const float top = std::max(a.y, b.y);
    const float right = std::min(a.x + a.width, b.x + b.width);
    const float bottom = std::min(a.y + a.height, b.y + b.height);
    return {left, top, std::max(0.0F, right - left), std::max(0.0F, bottom - top)};
}

void Scene::reset(float width, float height, Color background) {
    items_.clear();
    clips_.assign(1, Rect{0, 0, width, height});
    stack_.assign(1, 0);
    background_ = background;
}

void Scene::fill(const Rect& rect, Color color, float radius) {
    if (rect.width <= 0 || rect.height <= 0 || color.a == 0) return;
    items_.push_back({Item::Kind::Fill, stack_.back(), color, rect, 0, radius});
}

void Scene::frame(const Rect& rect, Color color, float width) {
    fill({rect.x, rect.y, rect.width, width}, color);
    fill({rect.x, rect.y + rect.height - width, rect.width, width}, color);
    fill({rect.x, rect.y + width, width, rect.height - 2 * width}, color);
    fill({rect.x + rect.width - width, rect.y + width, width, rect.height - 2 * width}, color);
}

void Scene::glyph(char32_t codepoint, float x, float baseline, float advance, float size,
                  Color color) {
    items_.push_back(
        {Item::Kind::Glyph, stack_.back(), color, {x, baseline, advance, 0}, codepoint, size});
}

float Scene::text(std::string_view utf8, float x, float baseline, float advance, float size,
                  Color color) {
    while (!utf8.empty()) {
        const auto decoded = base::decode_utf8(utf8);
        utf8.remove_prefix(decoded.length);
        const int cells = base::cell_width(decoded.value);
        const float width = advance * static_cast<float>(cells);
        if (cells > 0 && decoded.value > U' ') {
            glyph(decoded.value, x, baseline, width, size, color);
        } else if (cells == 0) {
            glyph(decoded.value, x - advance, baseline, 0, size, color);
        }
        x += width;
    }
    return x;
}

void Scene::push_clip(const Rect& rect) {
    LORICA_PRE(!stack_.empty() && clips_.size() < 65535);
    clips_.push_back(intersect(clips_[stack_.back()], rect));
    stack_.push_back(static_cast<std::uint16_t>(clips_.size() - 1));
}

void Scene::pop_clip() {
    LORICA_PRE(stack_.size() > 1);
    stack_.pop_back();
}

int cells_in(std::string_view utf8) noexcept {
    int cells = 0;
    while (!utf8.empty()) {
        const auto decoded = base::decode_utf8(utf8);
        utf8.remove_prefix(decoded.length);
        cells += base::cell_width(decoded.value);
    }
    return cells;
}

} // namespace velox::scene
