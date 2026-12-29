// Domain: rendering
// 描く四角 1 つ。GPU のシェーダーと Canvas が同じ並びを読む。
#pragma once
#include <cstddef>
#include <cstdint>

namespace velox::render {

/// shaders/scene.vert の Instance と同じ並び (std430)。
struct Instance {
    float x, y, width, height; // 物理ピクセル
    float u, v;                // 字形: アトラスの左上。塗り: u は角の丸み
    std::uint32_t color;       // RGBA8、sRGB
    std::uint32_t kind;        // 0: 塗り、1: 字形
};
static_assert(sizeof(Instance) == 32 && offsetof(Instance, u) == 16 &&
              offsetof(Instance, color) == 24 && offsetof(Instance, kind) == 28);

} // namespace velox::render
