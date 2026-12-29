// Domain: rendering
#include "velox/render/font.h"

#include "velox/base/log.h"
#include "velox/text/mapped_file.h"

#include <pictor/text/font_loader.h>
#include <pictor/text/text_rasterizer.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <span>
#include <utility>

namespace velox::render {

struct FontFace::Impl {
    pictor::FontLoader loader;
    pictor::FontHandle handle = pictor::INVALID_FONT;
};

std::string_view to_string(FontError error) noexcept {
    switch (error) {
        case FontError::NotReadable: return "フォントファイルを読めません";
        case FontError::NotTrueType: return "TrueType の輪郭を持たないフォントです";
    }
    std::unreachable();
}

FontFace::FontFace(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
FontFace::~FontFace() = default;

std::expected<std::shared_ptr<const FontFace>, FontError> FontFace::load(
    const std::filesystem::path& path) {
    const auto file = text::MappedFile::open(path);
    if (!file) return std::unexpected(FontError::NotReadable);
    auto impl = std::make_unique<Impl>();
    impl->handle = impl->loader.load_from_memory(file->bytes().data(), file->bytes().size(),
                                                 path.stem().string());
    if (impl->handle == pictor::INVALID_FONT) return std::unexpected(FontError::NotTrueType);
    std::shared_ptr<const FontFace> face(new FontFace(
        // NOLINTNEXTLINE(cpp-rules-C6.1): 非公開のコンストラクタを呼ぶため (§C2.2)
        std::move(impl)));
    // 輪郭を取り出せるかは描いてみないと分からない。どのフォントにもある字で確かめる。
    for (const char32_t probe : {U'0', U'A', U'あ', U'一', U'\u2192'}) {
        const auto image = face->rasterize(probe, 24);
        if (image && image->width > 0) return face;
    }
    return std::unexpected(FontError::NotTrueType);
}

bool FontFace::has(char32_t codepoint) const noexcept {
    return impl_->loader.has_glyph(impl_->handle, codepoint);
}

CellMetrics FontFace::metrics(float size) const noexcept {
    const auto* font = impl_->loader.get_metrics(impl_->handle);
    pictor::GlyphMetrics zero{};
    CellMetrics cell{size * 0.5F, size * 0.8F, size * 0.2F};
    if (font == nullptr || font->units_per_em == 0) return cell;
    const float scale = size / static_cast<float>(font->units_per_em);
    cell.ascent = std::ceil(font->ascender * scale);
    cell.descent = std::ceil(-font->descender * scale);
    if (impl_->loader.get_glyph_metrics(impl_->handle, U'0', size, zero))
        cell.advance = zero.advance_x;
    return cell;
}

std::optional<GlyphImage> FontFace::rasterize(char32_t codepoint, float size) const {
    if (!has(codepoint)) return std::nullopt;
    // 1 文字ごとに小さな作業用のアトラスへ描かせて写し取る。GPU 側の詰め込みは GlyphAtlas
    // が決める。
    const auto side = static_cast<std::uint32_t>(std::max(64.0F, std::ceil(size) * 3));
    pictor::TextRasterizer rasterizer(impl_->loader);
    GlyphImage image;
    try {
        const pictor::TextRasterizer::Config config{
            .atlas_width = side, .atlas_height = side, .font_size = size};
        if (!rasterizer.build_atlas(impl_->handle, {{codepoint, codepoint}}, config))
            return std::nullopt;
    } catch (const std::exception& error) {
        base::log_error(std::string("glyph rasterization failed: ") + error.what());
        return std::nullopt;
    }
    const auto* glyph = rasterizer.get_glyph(codepoint);
    if (glyph == nullptr) return std::nullopt;
    pictor::GlyphMetrics advance{};
    if (impl_->loader.get_glyph_metrics(impl_->handle, codepoint, size, advance))
        image.advance = advance.advance_x;
    image.width = static_cast<int>(glyph->metrics.width);
    image.height = static_cast<int>(glyph->metrics.height);
    image.left = static_cast<int>(glyph->metrics.bearing_x);
    image.top = static_cast<int>(glyph->metrics.bearing_y);
    if (image.width <= 0 || image.height <= 0) {
        image.width = image.height = 0;
        return image;
    }
    const auto* page = rasterizer.get_page(glyph->atlas_page);
    const auto column =
        static_cast<std::size_t>(std::lround(glyph->uv_x0 * static_cast<float>(side)));
    const auto row = static_cast<std::size_t>(std::lround(glyph->uv_y0 * static_cast<float>(side)));
    const auto width = static_cast<std::size_t>(image.width);
    image.pixels.reserve(width * static_cast<std::size_t>(image.height));
    const std::span<const std::uint8_t> pixels(page->pixels);
    for (std::size_t y = 0; y < static_cast<std::size_t>(image.height); ++y) {
        const auto line = pixels.subspan((row + y) * side + column, width);
        image.pixels.insert(image.pixels.end(), line.begin(), line.end());
    }
    return image;
}

} // namespace velox::render
