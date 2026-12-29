// Domain: rendering
// 1 フレームに描くもの。GPU を知らない並びで、入れた順に重ねて描く。
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

namespace velox::scene {

struct Color {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator==(const Color&) const = default;
};
[[nodiscard]] constexpr Color with_alpha(Color color, std::uint8_t alpha) noexcept {
    return {color.r, color.g, color.b, alpha};
}

/// 物理ピクセル。左上が原点で、y は下向き。
struct Rect {
    float x = 0, y = 0, width = 0, height = 0;
    bool operator==(const Rect&) const = default;
};
[[nodiscard]] Rect intersect(const Rect& a, const Rect& b) noexcept;

struct Item {
    enum class Kind : std::uint8_t { Fill, Glyph };
    Kind kind = Kind::Fill;
    std::uint16_t clip = 0; // Scene::clips の番号
    Color color;
    Rect rect; // Fill: 塗る範囲。Glyph: x はペンの位置、y はベースライン、width は割り当てた幅
    char32_t codepoint = 0; // Glyph だけ
    float size = 0;         // Fill: 角の丸み。Glyph: 文字の大きさ (px)
};

class Scene {
public:
    void reset(float width, float height, Color background);
    void fill(const Rect& rect, Color color, float radius = 0);
    /// 枠線。内側に width の太さで描く。
    void frame(const Rect& rect, Color color, float width = 1);
    /// 等幅の 1 文字。割り当てた幅より細い字形は中央に置く。
    void glyph(char32_t codepoint, float x, float baseline, float advance, float size, Color color);
    /// 等幅で 1 行書き、書き終わりの x を返す。advance は半角 1 桁の幅。
    float text(std::string_view utf8, float x, float baseline, float advance, float size,
               Color color);

    /// 以後に入れるものを rect の中だけに描く。pop_clip
    /// まで効き、外側の範囲とも重なる所だけになる。
    void push_clip(const Rect& rect);
    void pop_clip();

    [[nodiscard]] const std::vector<Item>& items() const noexcept { return items_; }
    [[nodiscard]] const std::vector<Rect>& clips() const noexcept { return clips_; }
    [[nodiscard]] Color background() const noexcept { return background_; }

private:
    std::vector<Item> items_;
    std::vector<Rect> clips_;
    std::vector<std::uint16_t> stack_;
    Color background_;
};

/// 半角を 1 桁と数えた桁数。
[[nodiscard]] int cells_in(std::string_view utf8) noexcept;

} // namespace velox::scene
