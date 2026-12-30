// Domain: rendering
// CPU で描く画面。GPU の用意ができるまでの間と、GPU を使えないときに使う。
// 色の混ぜ方は shaders/scene.frag と同じにして、GPU に替わっても見た目が変わらないようにする。
#pragma once
#include "instance.h"
#include "velox/base/jobs.h"
#include "velox/scene/scene.h"

#include <array>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace velox::render {

/// Thread-safety: main-thread-only (塗る所だけワーカーに分ける)
class Canvas {
public:
    /// atlas は 1 辺 side の濃さの画像。
    void draw(std::span<const Instance> instances, std::span<const std::uint8_t> atlas,
              std::uint32_t side, scene::Color background, std::uint32_t width,
              std::uint32_t height, base::JobPool& pool);
    /// 上の行から順に、1 画素ずつ 0xFFRRGGBB。
    [[nodiscard]] std::span<const std::uint32_t> pixels() const noexcept { return pixels_; }

private:
    using Density = std::array<float, 256>; // アトラスの濃さから、混ぜる割合への表
    struct Paint;
    struct Rows {
        int begin = 0, end = 0;
    };

    void paint_rows(std::span<const Paint> paints, std::span<const std::uint8_t> atlas,
                    std::uint32_t side, std::uint32_t background, Rows rows);
    const Density& density_of(std::uint32_t color);

    std::vector<std::uint32_t> pixels_;
    int width_ = 0;
    std::unordered_map<std::uint32_t, Density> densities_;
};

} // namespace velox::render
