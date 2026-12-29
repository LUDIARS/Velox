// Domain: rendering
#include "velox/render/font.h"

#include <fontconfig/fontconfig.h>

#include <memory>

namespace velox::render {

std::optional<FontFile> find_font(std::string_view family) {
    struct PatternDeleter {
        void operator()(FcPattern* pattern) const noexcept { ::FcPatternDestroy(pattern); }
    };
    using Pattern = std::unique_ptr<FcPattern, PatternDeleter>;
    const std::string name(family);
    const auto* wanted =
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): 文字の型 (§C2.5)
        reinterpret_cast<const FcChar8*>(name.c_str());
    const Pattern pattern(::FcPatternCreate());
    if (!pattern || !::FcPatternAddString(pattern.get(), FC_FAMILY, wanted)) return std::nullopt;
    ::FcPatternAddInteger(pattern.get(), FC_WEIGHT, FC_WEIGHT_REGULAR);
    ::FcPatternAddInteger(pattern.get(), FC_SLANT, FC_SLANT_ROMAN);
    ::FcConfigSubstitute(nullptr, pattern.get(), FcMatchPattern);
    ::FcDefaultSubstitute(pattern.get());
    FcResult result = FcResultNoMatch;
    const Pattern found(::FcFontMatch(nullptr, pattern.get(), &result));
    if (!found) return std::nullopt;
    // 近い別のフォントが返ることがあるので、名前が一致したときだけ使う。
    for (int i = 0;; ++i) {
        FcChar8* candidate = nullptr;
        if (::FcPatternGetString(found.get(), FC_FAMILY, i, &candidate) != FcResultMatch)
            return std::nullopt;
        if (::FcStrCmpIgnoreCase(candidate, wanted) == 0) break;
    }
    FcChar8* file = nullptr;
    if (::FcPatternGetString(found.get(), FC_FILE, 0, &file) != FcResultMatch) return std::nullopt;
    FontFile font;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): 文字の型 (§C2.5)
    font.path = reinterpret_cast<const char*>(file);
    FcCharSet* characters = nullptr;
    if (::FcPatternGetCharSet(found.get(), FC_CHARSET, 0, &characters) == FcResultMatch) {
        const std::shared_ptr<FcCharSet> kept(::FcCharSetCopy(characters), ::FcCharSetDestroy);
        font.covers = [kept](char32_t codepoint) {
            return ::FcCharSetHasChar(kept.get(), codepoint) != FcFalse;
        };
    } else {
        font.covers = [](char32_t) { return true; };
    }
    return font;
}

std::vector<std::string> default_fonts() {
    return {"DejaVu Sans Mono", "Liberation Mono", "Noto Sans Mono", "FreeMono"};
}

std::vector<std::string> fallback_fonts() {
    return {"IPAGothic",         "TakaoGothic", "VL Gothic", "BIZ UDGothic",
            "WenQuanYi Zen Hei", "DejaVu Sans", "Symbola"};
}

} // namespace velox::render
