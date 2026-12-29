// Domain: rendering
// 字形。Pictor の TrueType ラスタライザーを 1 文字単位で使う。
#pragma once
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace velox::render {

/// 濃さだけの画像。left と top はペンの位置から画像の左上まで (top はベースラインから上が正)。
struct GlyphImage {
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
    float advance = 0;
    std::vector<std::uint8_t> pixels;
};

/// 半角 1 桁の大きさ。
struct CellMetrics {
    float advance = 0;
    float ascent = 0;  // ベースラインより上
    float descent = 0; // ベースラインより下 (正の値)
};

enum class FontError : std::uint8_t { NotReadable, NotTrueType };
[[nodiscard]] std::string_view to_string(FontError error) noexcept;

/// 1 つのフォントファイル。
/// Thread-safety: 読み込んだあとは thread-safe
class FontFace {
public:
    /// .ttc は最初の書体を使う。輪郭が TrueType でないフォント (CFF) は使えない。
    [[nodiscard]] static std::expected<std::shared_ptr<const FontFace>, FontError> load(
        const std::filesystem::path& path);
    ~FontFace();
    FontFace(const FontFace&) = delete;
    FontFace& operator=(const FontFace&) = delete;

    [[nodiscard]] bool has(char32_t codepoint) const noexcept;
    [[nodiscard]] CellMetrics metrics(float size) const noexcept;
    /// 字形が無ければ nullopt。空白のように描くものが無い字は、大きさ 0 の画像。
    [[nodiscard]] std::optional<GlyphImage> rasterize(char32_t codepoint, float size) const;

private:
    struct Impl;
    explicit FontFace(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

struct FontFile {
    std::filesystem::path path;
    std::function<bool(char32_t)> covers; // その字を持つか。ファイルを読まずに分かる
};
/// フォント名からファイルの場所を探す。無ければ nullopt。
/// Thread-safety: thread-safe
[[nodiscard]] std::optional<FontFile> find_font(std::string_view family);

/// 名前で選んだフォント。中身は大きい (日本語のもので 10MB ほど) ので、初めて要るときに読む。
/// Thread-safety: thread-safe
class FontSource {
public:
    explicit FontSource(std::string name) : name_(std::move(name)) {}

    /// 見つからないか、読めなければ nullptr。
    [[nodiscard]] const FontFace* face() const;
    /// その字を持っているときだけ読む。持っていなければ nullptr。
    [[nodiscard]] const FontFace* face_for(char32_t codepoint) const;

private:
    const std::optional<FontFile>& file() const;

    std::string name_;
    mutable std::once_flag searched_, loaded_;
    mutable std::optional<FontFile> file_;
    mutable std::shared_ptr<const FontFace> face_;
};

/// この OS で本文に使う名前と、足りない文字を補う名前の、既定の並び。
[[nodiscard]] std::vector<std::string> default_fonts();
[[nodiscard]] std::vector<std::string> fallback_fonts();

} // namespace velox::render
