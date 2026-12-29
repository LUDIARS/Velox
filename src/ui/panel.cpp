// Domain: ui
#include "velox/ui/panel.h"

#include "velox/base/unicode.h"

#include <tela/control_visual.hpp>
#include <tela/gpu_frame.hpp>
#include <tela/runtime.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace velox::ui {
namespace {

using scene::Color;
using scene::Rect;
using scene::Scene;

tela::Color to_tela(Color color) noexcept { return {color.r, color.g, color.b, color.a}; }
Color from_tela(tela::Color color) noexcept { return {color.r, color.g, color.b, color.a}; }
Rect from_tela(const tela::Rect& rect) noexcept {
    return {rect.x, rect.y, rect.width, rect.height};
}
Rect scaled(const tela::Rect& rect, float scale) noexcept {
    return {rect.x * scale, rect.y * scale, rect.width * scale, rect.height * scale};
}

tela::Key to_tela(base::Key key) noexcept {
    switch (key) {
        case base::Key::Tab: return tela::Key::tab;
        case base::Key::Enter: return tela::Key::enter;
        case base::Key::Escape: return tela::Key::escape;
        case base::Key::Backspace: return tela::Key::backspace;
        case base::Key::Delete: return tela::Key::delete_forward;
        case base::Key::Left: return tela::Key::left;
        case base::Key::Right: return tela::Key::right;
        case base::Key::Up: return tela::Key::up;
        case base::Key::Down: return tela::Key::down;
        case base::Key::Home: return tela::Key::home;
        case base::Key::End: return tela::Key::end;
        case base::Key::PageUp: return tela::Key::page_up;
        case base::Key::PageDown: return tela::Key::page_down;
        case base::Key::A: return tela::Key::a;
        default: return tela::Key::none;
    }
}

} // namespace

struct Panel::Impl {
    tela::Runtime runtime;
    FontShape font;
    float scale = 1;
    std::uint64_t revision = 0;
    std::uint64_t pointer_sequence = 0;
    std::uint64_t key_sequence = 0;
    std::uint64_t gesture = 0;

    void text(Scene& scene, const tela::LayerText& item) const;
    void line(Scene& scene, std::string_view text, const tela::LayerText& item, float y) const;
};

Panel::Panel() : impl_(std::make_unique<Impl>()) {}
Panel::~Panel() = default;

void Panel::arrange(std::uint32_t width, std::uint32_t height, const Look& look) {
    auto& impl = *impl_;
    const auto& theme = *look.theme;
    tela::Theme colors;
    colors.panel = to_tela(theme.panel);
    colors.text = to_tela(theme.foreground);
    colors.button = to_tela(theme.background);
    colors.pressed = to_tela(theme.selection);
    colors.field = to_tela(theme.field);
    colors.accent = to_tela(theme.accent);
    colors.muted = to_tela(theme.muted);
    colors.good = to_tela(theme.good);
    colors.warning = to_tela(theme.warning);
    colors.bad = to_tela(theme.bad);
    colors.font_size = look.font_size;
    colors.line_height = std::round(look.font_size * 1.5F);
    impl.runtime.theme(colors);
    if (impl.font.advance != look.font.advance || impl.revision == 0) {
        impl.font = look.font;
        impl.runtime.text_measure([advance = look.font.advance](std::string_view text, float size) {
            return static_cast<float>(scene::cells_in(text)) * size * advance;
        });
    }
    impl.font = look.font;
    const float scale = std::clamp(look.scale, 0.25F, 8.0F);
    const auto& now = impl.runtime.viewport();
    if (impl.revision != 0 && now.width == static_cast<int>(width) &&
        now.height == static_cast<int>(height) && impl.scale == scale)
        return;
    // Tela が受け付ける大きさを超える画面では、部品を置く範囲だけを縮める。
    constexpr std::uint32_t kMaxSide = 16384;
    constexpr std::uint32_t kMaxArea = 16777216;
    const std::uint32_t w = std::min(width, kMaxSide);
    const std::uint32_t h = std::min({height, kMaxSide, kMaxArea / std::max(w, 1U)});
    impl.scale = scale;
    impl.runtime.viewport({.host_id = "velox",
                           .view_id = "window",
                           .revision = ++impl.revision,
                           .desktop_x = 0,
                           .desktop_y = 0,
                           .width = static_cast<int>(w),
                           .height = static_cast<int>(h),
                           .dpi_scale = scale,
                           .visible = true,
                           .focused = true});
}

void Panel::declare(tela::Document document) { impl_->runtime.document(std::move(document)); }

void Panel::Impl::line(Scene& scene, std::string_view text, const tela::LayerText& item,
                       float y) const {
    const float height = (font.ascent + font.descent) * item.font_px;
    const float baseline = std::round(y + (item.line_px - height) / 2 + font.ascent * item.font_px);
    scene.text(text, item.box.x, baseline, item.font_px * font.advance, item.font_px,
               from_tela(item.color));
}

void Panel::Impl::text(Scene& scene, const tela::LayerText& item) const {
    scene.push_clip(from_tela(item.clip));
    if (!item.wrap) {
        line(scene, item.text, item, item.box.y);
        scene.pop_clip();
        return;
    }
    const int columns =
        std::max(1, static_cast<int>(item.box.width / (item.font_px * font.advance)));
    std::string_view rest = item.text;
    for (float y = item.box.y;
         !rest.empty() && y + item.line_px <= item.box.y + item.box.height + 0.5F;
         y += item.line_px) {
        std::size_t length = 0;
        for (int used = 0; length < rest.size() && rest[length] != '\n';) {
            const auto decoded = base::decode_utf8(rest.substr(length));
            used += base::cell_width(decoded.value);
            if (used > columns) break;
            length += decoded.length;
        }
        line(scene, rest.substr(0, length), item, y);
        rest.remove_prefix(
            std::min(rest.size(), length + (length < rest.size() && rest[length] == '\n' ? 1 : 0)));
    }
    scene.pop_clip();
}

void Panel::draw(Scene& scene) const {
    // 層の数を十分に取ると、宣言した順のまま並ぶ。
    const auto frame = tela::plan_gpu_frame(impl_->runtime, {.max_layers = 4096});
    for (const auto& step : frame.steps) {
        if (const auto* quad = std::get_if<tela::GpuQuad>(&step)) {
            scene.push_clip(from_tela(quad->clip));
            scene.fill(from_tela(quad->rect), from_tela(quad->color), quad->radius);
            scene.pop_clip();
            continue;
        }
        for (const auto& item : frame.layers[std::get<tela::GpuLayerDraw>(step).index].items)
            if (const auto* text = std::get_if<tela::LayerText>(&item)) impl_->text(scene, *text);
    }
    impl_->runtime.frame_presented();
}

bool Panel::pointer(Pointer phase, float x, float y, float wheel) {
    auto& impl = *impl_;
    const bool inside =
        impl.runtime.hit(x / impl.scale, y / impl.scale) != tela::InputPolicy::passthrough;
    const bool captured = impl.runtime.captured();
    if (phase == Pointer::Down) {
        ++impl.gesture;
        if (!inside) impl.runtime.blur();
    }
    if (!inside && !captured) return false;
    tela::HostPointerEvent event;
    event.sequence = ++impl.pointer_sequence;
    event.viewport_revision = impl.revision;
    event.gesture_id = impl.gesture;
    event.phase = phase == Pointer::Down    ? tela::PointerPhase::down
                  : phase == Pointer::Up    ? tela::PointerPhase::up
                  : phase == Pointer::Wheel ? tela::PointerPhase::wheel
                                            : tela::PointerPhase::move;
    event.button = phase == Pointer::Down || phase == Pointer::Up ? tela::PointerButton::primary
                                                                  : tela::PointerButton::none;
    event.desktop_x = static_cast<int>(x);
    event.desktop_y = static_cast<int>(y);
    event.wheel_y = wheel;
    impl.runtime.pointer(event, tela::InputSource::native);
    return true;
}

bool Panel::key(base::Key key, base::Modifiers modifiers) {
    if (!has_focus()) return false;
    const auto known = to_tela(key);
    if (known == tela::Key::none) return false;
    const std::uint32_t bits = (modifiers.shift ? tela::modifier_shift : 0) |
                               (modifiers.control ? tela::modifier_control : 0) |
                               (modifiers.alt ? tela::modifier_alt : 0);
    return impl_->runtime.key(
        {.sequence = ++impl_->key_sequence, .key = known, .pressed = true, .modifiers = bits});
}

bool Panel::text(std::string_view utf8) {
    return has_focus() &&
           impl_->runtime.text({.sequence = ++impl_->key_sequence, .text = std::string(utf8)});
}

void Panel::focus(const std::string& id) { impl_->runtime.focus(id); }
void Panel::blur() { impl_->runtime.blur(); }
bool Panel::has_focus() const noexcept { return !impl_->runtime.focused().empty(); }

const std::string& Panel::focused() const noexcept { return impl_->runtime.focused(); }

std::string Panel::selected_text() const {
    const auto& id = impl_->runtime.focused();
    const auto* const state = impl_->runtime.state(id);
    if (state == nullptr) return {};
    for (const auto& placed : impl_->runtime.elements()) {
        if (placed.element.id != id) continue;
        const auto [begin, end] = std::minmax(state->caret, state->anchor);
        return placed.element.value.text.substr(begin, end - begin);
    }
    return {};
}

std::size_t Panel::field_caret() const {
    const auto* const state = impl_->runtime.state(impl_->runtime.focused());
    return state != nullptr ? state->caret : 0;
}

Rect Panel::bounds(std::string_view id) const {
    for (const auto& placed : impl_->runtime.elements())
        if (placed.element.id == id) return scaled(placed.bounds, impl_->scale);
    return {};
}

Rect Panel::caret() const {
    const auto& runtime = impl_->runtime;
    const auto& id = runtime.focused();
    const auto* const state = runtime.state(id);
    for (const auto& placed : runtime.elements()) {
        if (placed.element.id != id) continue;
        // 欄の中のカーソルは、最後に描く縦棒。
        const auto items =
            tela::control_visual({placed, state, true, runtime.theme(), runtime.text_measure()});
        if (!items.empty())
            if (const auto* bar = std::get_if<tela::VisualRect>(&items.back()))
                return scaled(bar->rect, impl_->scale);
        return scaled(placed.bounds, impl_->scale);
    }
    return {};
}

} // namespace velox::ui
