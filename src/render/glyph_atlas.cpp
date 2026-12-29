// Domain: rendering
#include "glyph_atlas.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace velox::render {
namespace {

constexpr float kSizeStep = 4; // 大きさは 1/4 px 刻みで区別する

/// どのフォントにも無い文字の印。中の空いた四角。
GlyphImage missing_box(float size) {
    GlyphImage image;
    image.width = std::max(3, static_cast<int>(size * 0.45F));
    image.height = std::max(4, static_cast<int>(size * 0.7F));
    image.left = 1;
    image.top = image.height;
    image.advance = static_cast<float>(image.width + 2);
    image.pixels.assign(
        static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height), 0);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const bool edge = x == 0 || y == 0 || x == image.width - 1 || y == image.height - 1;
            if (edge) image.pixels[static_cast<std::size_t>(y * image.width + x)] = 160;
        }
    }
    return image;
}

} // namespace

GlyphAtlas::Key GlyphAtlas::key_of(char32_t codepoint, float size) noexcept {
    return static_cast<Key>(std::lround(size * kSizeStep)) << 32 | codepoint;
}

void GlyphAtlas::clear() noexcept {
    slots_.clear();
    uploads_.clear();
    shelf_x_ = shelf_y_ = shelf_height_ = 0;
}

void GlyphAtlas::keep_page(bool keep) {
    if (keep) {
        clear();
        page_.assign(static_cast<std::size_t>(kSide) * kSide, 0);
    } else {
        page_ = {};
    }
}

void GlyphAtlas::set_faces(std::vector<std::shared_ptr<const FontSource>> faces) {
    faces_ = std::move(faces);
    clear();
}

GlyphImage GlyphAtlas::draw(char32_t codepoint, float size) const {
    for (const auto& source : faces_) {
        const auto* const face = source->face_for(codepoint);
        if (face == nullptr) continue;
        if (auto image = face->rasterize(codepoint, size)) return std::move(*image);
    }
    return missing_box(size);
}

bool GlyphAtlas::place(Key key, GlyphImage image) {
    GlyphSlot slot;
    slot.advance = image.advance;
    if (image.width > 0 && image.height > 0) {
        const auto width = static_cast<std::uint32_t>(image.width);
        const auto height = static_cast<std::uint32_t>(image.height);
        if (shelf_x_ + width + 1 > kSide) {
            shelf_y_ += shelf_height_ + 1;
            shelf_x_ = shelf_height_ = 0;
        }
        if (width > kSide || shelf_y_ + height > kSide) return false;
        slot.u = static_cast<std::uint16_t>(shelf_x_);
        slot.v = static_cast<std::uint16_t>(shelf_y_);
        slot.width = static_cast<std::uint16_t>(width);
        slot.height = static_cast<std::uint16_t>(height);
        slot.left = static_cast<std::int16_t>(image.left);
        slot.top = static_cast<std::int16_t>(image.top);
        shelf_x_ += width + 1;
        shelf_height_ = std::max(shelf_height_, height);
        if (!page_.empty())
            for (std::size_t row = 0; row < height; ++row)
                std::ranges::copy(
                    std::span(image.pixels).subspan(row * width, width),
                    page_.begin() + static_cast<std::ptrdiff_t>((slot.v + row) * kSide + slot.u));
        uploads_.push_back({slot.u, slot.v, slot.width, slot.height, std::move(image.pixels)});
    }
    slots_[key] = slot;
    return true;
}

void GlyphAtlas::prepare(std::span<const scene::Item> items) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<std::pair<Key, const scene::Item*>> wanted;
        for (const auto& item : items) {
            if (item.kind != scene::Item::Kind::Glyph) continue;
            const Key key = key_of(item.codepoint, item.size);
            if (slots_.try_emplace(key).second) wanted.emplace_back(key, &item);
        }
        if (wanted.empty()) return;
        std::vector<GlyphImage> images(wanted.size());
        const auto draw_one = [&](std::size_t i) {
            images[i] = draw(wanted[i].second->codepoint, wanted[i].second->size);
        };
        constexpr std::size_t kWorthSharing = 8;
        if (wanted.size() >= kWorthSharing) {
            pool_.parallel_for(wanted.size(), base::Priority::High, draw_one);
        } else {
            for (std::size_t i = 0; i < wanted.size(); ++i) draw_one(i);
        }
        bool fits = true;
        for (std::size_t i = 0; i < wanted.size() && fits; ++i)
            fits = place(wanted[i].first, std::move(images[i]));
        if (fits) return;
        clear();
    }
}

const GlyphSlot& GlyphAtlas::find(char32_t codepoint, float size) const noexcept {
    static constexpr GlyphSlot kNothing;
    const auto found = slots_.find(key_of(codepoint, size));
    return found == slots_.end() ? kNothing : found->second;
}

} // namespace velox::render
