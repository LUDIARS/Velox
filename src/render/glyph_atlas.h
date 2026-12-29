// Domain: rendering
// 字形をどこに置いたかの表。足りない字形だけをその場で描き、1 枚の画像に詰める。
#pragma once
#include "velox/base/jobs.h"
#include "velox/render/font.h"
#include "velox/scene/scene.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace velox::render {

/// アトラスの中の字形。大きさ 0 なら描くものが無い。
struct GlyphSlot {
    std::uint16_t u = 0, v = 0, width = 0, height = 0;
    std::int16_t left = 0, top = 0;
    float advance = 0;
};
/// GPU へ写す部分。
struct AtlasUpload {
    std::uint16_t u = 0, v = 0, width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
};

/// Thread-safety: main-thread-only (字形を描く所だけワーカーに分ける)
class GlyphAtlas {
public:
    static constexpr std::uint32_t kSide = 2048;

    explicit GlyphAtlas(base::JobPool& pool) : pool_(pool) {}

    /// 前にあるものほど優先する。置いた字形は捨てる。
    void set_faces(std::vector<std::shared_ptr<const FontSource>> faces);
    /// items に出てくる字形を全部置く。入りきらなければ、置いたものを捨ててから今回の分だけを置く。
    void prepare(std::span<const scene::Item> items);
    [[nodiscard]] const GlyphSlot& find(char32_t codepoint, float size) const noexcept;
    /// 前回から増えた部分。受け取った側が GPU へ写す。
    [[nodiscard]] std::vector<AtlasUpload> take_uploads() noexcept {
        return std::exchange(uploads_, {});
    }

    /// CPU で描く間だけ、詰めた画像の全体を手元にも持つ。始めるときは、置いた字形を捨てる。
    void keep_page(bool keep);
    /// 1 辺 kSide。持っていなければ空。
    [[nodiscard]] std::span<const std::uint8_t> page() const noexcept { return page_; }

private:
    using Key = std::uint64_t;
    [[nodiscard]] static Key key_of(char32_t codepoint, float size) noexcept;
    [[nodiscard]] GlyphImage draw(char32_t codepoint, float size) const;
    [[nodiscard]] bool place(Key key, GlyphImage image);
    void clear() noexcept;

    base::JobPool& pool_;
    std::vector<std::shared_ptr<const FontSource>> faces_;
    std::unordered_map<Key, GlyphSlot> slots_;
    std::vector<AtlasUpload> uploads_;
    std::vector<std::uint8_t> page_;
    std::uint32_t shelf_x_ = 0, shelf_y_ = 0, shelf_height_ = 0;
};

} // namespace velox::render
