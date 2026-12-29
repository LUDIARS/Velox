// Domain: rendering
// Scene を画面に出す。ウィンドウは呼び出し側が持ち、ここは Pictor の Vulkan の上で描く。
#pragma once
#include "velox/base/clock.h"
#include "velox/base/jobs.h"
#include "velox/render/font.h"
#include "velox/scene/scene.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace velox::render {

/// 描く先のウィンドウ。
struct Surface {
    enum class Type : std::uint8_t { Win32, Xlib, Wayland };
    Type type = Type::Win32;
    void* display = nullptr; // Win32: HINSTANCE、Xlib: Display*、Wayland: wl_display*
    void* window = nullptr;  // Win32: HWND、Wayland: wl_surface*
    std::uint64_t xid = 0;   // Xlib: Window
    std::function<std::pair<std::uint32_t, std::uint32_t>()> size; // 描く範囲の物理ピクセル数
};

enum class RenderError : std::uint8_t { VulkanUnavailable, OutOfMemory, DeviceLost };
[[nodiscard]] std::string_view to_string(RenderError error) noexcept;

/// 1 フレームの結果。時間は ms。
struct FrameReport {
    bool presented = false; // false なら、大きさの変更などで今回は出せなかった。もう一度描く
    std::uint32_t width = 0, height = 0;
    std::uint32_t image = 0, images = 0; // スワップチェーンの何枚目に描いたか
    std::size_t glyphs = 0;              // 画面に出した字形の数
    double glyph_ms = 0;                 // 字形の用意と並びの組み立て
    double acquire_ms = 0;               // 画像の取得と、前のフレームの完了待ち
    double submit_ms = 0;                // 命令の記録と提出
    double present_ms = 0;               // Present の呼び出し
    base::Time end;                      // Present の呼び出しが戻った時刻
};

/// Thread-safety: main-thread-only
class Renderer {
public:
    struct Config {
        bool vsync = false;      // 既定は垂直同期を待たない。入力から表示までを最短にする
        bool validation = false; // Vulkan の検証レイヤー (開発用)
    };
    [[nodiscard]] static std::expected<Renderer, RenderError> create(Surface surface,
                                                                     base::JobPool& pool,
                                                                     const Config& config);
    ~Renderer();
    Renderer(Renderer&&) noexcept;
    Renderer& operator=(Renderer&&) noexcept;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void set_fonts(std::vector<std::shared_ptr<const FontFace>> faces);
    [[nodiscard]] std::expected<FrameReport, RenderError> draw(const scene::Scene& scene);
    /// ウィンドウの大きさが変わった。次の draw で作り直す。
    void resized() noexcept;

private:
    struct Impl;
    explicit Renderer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::render
