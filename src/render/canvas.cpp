// Domain: rendering
#include "canvas.h"

#include <algorithm>
#include <cmath>

namespace velox::render {
namespace {

constexpr std::size_t kSteps = 4096;

/// sRGB とリニアの間の変換表。
struct Tables {
    std::array<float, 256> linear{};
    std::array<std::uint8_t, kSteps> encoded{};

    Tables() {
        for (std::size_t i = 0; i < linear.size(); ++i) {
            const float c = static_cast<float>(i) / 255.0F;
            linear[i] = c <= 0.04045F ? c / 12.92F : std::pow((c + 0.055F) / 1.055F, 2.4F);
        }
        for (std::size_t i = 0; i < kSteps; ++i) {
            const float c = static_cast<float>(i) / static_cast<float>(kSteps - 1);
            const float s =
                c <= 0.0031308F ? c * 12.92F : 1.055F * std::pow(c, 1.0F / 2.4F) - 0.055F;
            encoded[i] = static_cast<std::uint8_t>(std::lround(s * 255.0F));
        }
    }
};

const Tables& tables() {
    static const Tables instance;
    return instance;
}

struct Linear {
    float r = 0, g = 0, b = 0;
};

Linear linear_of(std::uint32_t rgba) {
    const auto& linear = tables().linear;
    return {linear[rgba & 0xFF], linear[rgba >> 8 & 0xFF], linear[rgba >> 16 & 0xFF]};
}

/// RGBA8 (r が下位) から 0xFFRRGGBB へ。
constexpr std::uint32_t pixel_of(std::uint32_t rgba) noexcept {
    return 0xFF000000U | (rgba & 0xFF) << 16 | (rgba & 0xFF00) | (rgba >> 16 & 0xFF);
}

void blend(std::uint32_t& pixel, const Linear& source, float alpha) {
    const auto& [linear, encoded] = tables();
    const auto mix = [&](std::uint32_t under, float over) {
        const float value = over * alpha + linear[under] * (1 - alpha);
        const auto step = static_cast<std::size_t>(value * static_cast<float>(kSteps - 1) + 0.5F);
        return static_cast<std::uint32_t>(encoded[std::min(step, kSteps - 1)]);
    };
    pixel = 0xFF000000U | mix(pixel >> 16 & 0xFF, source.r) << 16 |
            mix(pixel >> 8 & 0xFF, source.g) << 8 | mix(pixel & 0xFF, source.b);
}

/// 角の丸い四角の、点 (x, y) での濃さ。x と y は四角の中心から。
float rounded(float x, float y, float half_width, float half_height, float radius) {
    const float dx = std::abs(x) - half_width + radius;
    const float dy = std::abs(y) - half_height + radius;
    const float d = std::hypot(std::max(dx, 0.0F), std::max(dy, 0.0F)) +
                    std::min(std::max(dx, dy), 0.0F) - radius;
    return std::clamp(0.5F - d, 0.0F, 1.0F);
}

} // namespace

struct Canvas::Paint {
    Instance shape;
    int left = 0, top = 0, right = 0, bottom = 0; // 画素の中心が四角の中にある範囲
    Linear color;
    const Density* density = nullptr; // 字形だけ
};

const Canvas::Density& Canvas::density_of(std::uint32_t color) {
    const auto [found, added] = densities_.try_emplace(color);
    if (added) {
        const Linear c = linear_of(color);
        const float luminance = c.r * 0.2126F + c.g * 0.7152F + c.b * 0.0722F;
        const float power = std::lerp(0.62F, 0.95F, std::sqrt(luminance));
        const float alpha = static_cast<float>(color >> 24) / 255.0F;
        for (std::size_t i = 0; i < found->second.size(); ++i)
            found->second[i] = alpha * std::pow(static_cast<float>(i) / 255.0F, power);
    }
    return found->second;
}

void Canvas::draw(std::span<const Instance> instances, std::span<const std::uint8_t> atlas,
                  std::uint32_t side, scene::Color background, std::uint32_t width,
                  std::uint32_t height, base::JobPool& pool) {
    pixels_.resize(static_cast<std::size_t>(width) * height);
    width_ = static_cast<int>(width);
    if (densities_.size() > 256) densities_.clear(); // 色を何度も変えたときに溜め続けない
    std::vector<Paint> paints;
    paints.reserve(instances.size());
    const auto edge = [](float at, int most) {
        return static_cast<int>(std::clamp(std::ceil(at - 0.5F), 0.0F, static_cast<float>(most)));
    };
    const int rows = static_cast<int>(height);
    for (const auto& shape : instances) {
        Paint paint{.shape = shape,
                    .left = edge(shape.x, width_),
                    .top = edge(shape.y, rows),
                    .right = edge(shape.x + shape.width, width_),
                    .bottom = edge(shape.y + shape.height, rows),
                    .color = linear_of(shape.color)};
        if (paint.left >= paint.right || paint.top >= paint.bottom) continue;
        if (shape.kind == 1) paint.density = &density_of(shape.color);
        paints.push_back(paint);
    }
    const std::uint32_t clear =
        0xFF000000U | static_cast<std::uint32_t>(background.r) << 16 |
        static_cast<std::uint32_t>(background.g) << 8 | static_cast<std::uint32_t>(background.b);
    constexpr int kBand = 64;
    pool.parallel_for(static_cast<std::size_t>((rows + kBand - 1) / kBand), base::Priority::High,
                      [&](std::size_t band) {
                          const int begin = static_cast<int>(band) * kBand;
                          paint_rows(paints, atlas, side, clear,
                                     {begin, std::min(rows, begin + kBand)});
                      });
}

void Canvas::paint_rows(std::span<const Paint> paints, std::span<const std::uint8_t> atlas,
                        std::uint32_t side, std::uint32_t background, Rows rows) {
    const auto line = [this](int y) {
        return std::span(pixels_).subspan(
            static_cast<std::size_t>(y) * static_cast<std::size_t>(width_),
            static_cast<std::size_t>(width_));
    };
    for (int y = rows.begin; y < rows.end; ++y) std::ranges::fill(line(y), background);
    for (const auto& paint : paints) {
        const auto& shape = paint.shape;
        const int top = std::max(paint.top, rows.begin);
        const int bottom = std::min(paint.bottom, rows.end);
        const auto left = static_cast<std::size_t>(paint.left);
        const auto count = static_cast<std::size_t>(paint.right - paint.left);
        const float alpha = static_cast<float>(shape.color >> 24) / 255.0F;
        for (int y = top; y < bottom; ++y) {
            const auto target = line(y).subspan(left, count);
            const float dy = static_cast<float>(y) + 0.5F - shape.y;
            if (paint.density != nullptr) {
                const auto v = static_cast<std::size_t>(shape.v + dy);
                const auto u =
                    static_cast<std::size_t>(shape.u + static_cast<float>(left) + 0.5F - shape.x);
                const auto source = atlas.subspan(v * side + u, count);
                for (std::size_t i = 0; i < count; ++i)
                    if (source[i] != 0)
                        blend(target[i], paint.color, (*paint.density)[source[i]]);
            } else if (shape.u > 0) {
                const float half_width = shape.width / 2;
                const float half_height = shape.height / 2;
                for (std::size_t i = 0; i < count; ++i) {
                    const float dx = static_cast<float>(left + i) + 0.5F - shape.x;
                    const float inside = rounded(dx - half_width, dy - half_height, half_width,
                                                 half_height, shape.u);
                    if (inside > 0) blend(target[i], paint.color, alpha * inside);
                }
            } else if (alpha >= 1) {
                std::ranges::fill(target, pixel_of(shape.color));
            } else {
                for (auto& pixel : target) blend(pixel, paint.color, alpha);
            }
        }
    }
}

} // namespace velox::render
