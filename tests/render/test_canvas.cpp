// Domain: rendering
#include "canvas.h"

#include <lapilli/test/check.hpp>

#include <algorithm>
#include <cmath>

using namespace velox;
using render::Canvas;
using render::Instance;

namespace {

constexpr std::uint32_t kSide = 16;

std::uint32_t rgba(std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a = 255) {
    return r | g << 8 | b << 16 | a << 24;
}
float to_linear(float c) {
    return c <= 0.04045F ? c / 12.92F : std::pow((c + 0.055F) / 1.055F, 2.4F);
}
float to_srgb(float c) {
    return c <= 0.0031308F ? c * 12.92F : 1.055F * std::pow(c, 1 / 2.4F) - 0.055F;
}
/// シェーダーと同じ、リニアでの混ぜ合わせ。
int mixed(int under, int over, float alpha) {
    const float value = to_linear(static_cast<float>(over) / 255) * alpha +
                        to_linear(static_cast<float>(under) / 255) * (1 - alpha);
    return static_cast<int>(std::lround(to_srgb(value) * 255));
}
bool near(int a, int b) { return std::abs(a - b) <= 1; }

struct Fixture {
    base::JobPool pool{2};
    Canvas canvas;
    std::vector<std::uint8_t> atlas = std::vector<std::uint8_t>(kSide * kSide);

    std::uint32_t at(std::uint32_t x, std::uint32_t y) const {
        return canvas.pixels()[y * 200 + x];
    }
    void draw(const std::vector<Instance>& instances) {
        canvas.draw(instances, atlas, kSide, {10, 20, 30}, 200, 150, pool);
    }
};

} // namespace

LAPILLI_TEST("塗りは、画素の中心が中にある所だけに出る") {
    Fixture f;
    f.draw({{2, 70, 3, 2, 0, 0, rgba(1, 2, 3), 0}, {-5, -5, 5.6F, 5.4F, 0, 0, rgba(9, 9, 9), 0}});
    LAPILLI_CHECK_EQ(f.at(1, 70), 0xFF0A141EU);
    LAPILLI_CHECK_EQ(f.at(2, 70), 0xFF010203U);
    LAPILLI_CHECK_EQ(f.at(4, 71), 0xFF010203U);
    LAPILLI_CHECK_EQ(f.at(5, 71), 0xFF0A141EU);
    LAPILLI_CHECK_EQ(f.at(2, 72), 0xFF0A141EU);
    LAPILLI_CHECK_EQ(f.at(0, 0), 0xFF0A141EU); // 0.4 しか入っていない
    LAPILLI_CHECK_EQ(f.at(199, 149), 0xFF0A141EU);
}

LAPILLI_TEST("透ける塗りは、リニアの明るさで混ざる") {
    Fixture f;
    for (const std::uint32_t alpha : {1U, 60U, 128U, 254U}) {
        f.draw({{0, 0, 200, 150, 0, 0, rgba(200, 90, 255, alpha), 0}});
        const float part = static_cast<float>(alpha) / 255;
        const auto pixel = f.at(100, 100);
        LAPILLI_CHECK(near(static_cast<int>(pixel >> 16 & 255), mixed(10, 200, part)));
        LAPILLI_CHECK(near(static_cast<int>(pixel >> 8 & 255), mixed(20, 90, part)));
        LAPILLI_CHECK(near(static_cast<int>(pixel & 255), mixed(30, 255, part)));
    }
}

LAPILLI_TEST("角の丸い塗りは、角が空き、中は詰まる") {
    Fixture f;
    f.draw({{10, 10, 20, 12, 4, 0, rgba(255, 255, 255), 0}});
    LAPILLI_CHECK_EQ(f.at(10, 10), 0xFF0A141EU);
    LAPILLI_CHECK_EQ(f.at(29, 21), 0xFF0A141EU);
    LAPILLI_CHECK_EQ(f.at(20, 10), 0xFFFFFFFFU);
    LAPILLI_CHECK_EQ(f.at(10, 16), 0xFFFFFFFFU);
    LAPILLI_CHECK_EQ(f.at(20, 16), 0xFFFFFFFFU);
}

LAPILLI_TEST("字形はアトラスの濃さで混ざり、帯の境目をまたいでも切れない") {
    Fixture f;
    for (std::uint32_t y = 0; y < 8; ++y)
        for (std::uint32_t x = 0; x < 4; ++x)
            f.atlas[(y + 3) * kSide + x + 5] = static_cast<std::uint8_t>(x * 85);
    // 64 段目の前後にまたがる
    f.draw({{50, 60, 4, 8, 5, 3, rgba(255, 255, 255), 1}});
    for (std::uint32_t y = 60; y < 68; ++y) {
        LAPILLI_CHECK_EQ(f.at(50, y), 0xFF0A141EU);
        LAPILLI_CHECK_EQ(f.at(53, y), 0xFFFFFFFFU);
        const auto half = static_cast<int>(f.at(51, y) >> 16 & 255);
        LAPILLI_CHECK(near(half, mixed(10, 255, std::pow(85.0F / 255, 0.95F))));
    }
    LAPILLI_CHECK_EQ(f.at(50, 59), 0xFF0A141EU);
    LAPILLI_CHECK_EQ(f.at(53, 68), 0xFF0A141EU);
}
