// Domain: rendering
#include "velox/base/wide.h"
#include "velox/render/font.h"

#include <dwrite.h>
#include <windows.h>
#include <wrl/client.h>

#include <utility>

namespace velox::render {
namespace {

using Microsoft::WRL::ComPtr;

/// DirectWrite はフォントの場所を調べるためだけに使う。描画は Pictor が行う。
std::optional<std::filesystem::path> path_of(IDWriteFontFace& face) {
    UINT32 count = 1;
    ComPtr<IDWriteFontFile> file;
    if (FAILED(face.GetFiles(&count, &file)) || count == 0 || !file) return std::nullopt;
    const void* key = nullptr;
    UINT32 key_size = 0;
    ComPtr<IDWriteFontFileLoader> loader;
    ComPtr<IDWriteLocalFontFileLoader> local;
    if (FAILED(file->GetReferenceKey(&key, &key_size)) || FAILED(file->GetLoader(&loader)) ||
        FAILED(loader.As(&local))) {
        return std::nullopt;
    }
    UINT32 length = 0;
    if (FAILED(local->GetFilePathLengthFromKey(key, key_size, &length))) return std::nullopt;
    std::wstring path(length + 1, L'\0');
    if (FAILED(local->GetFilePathFromKey(key, key_size, path.data(), length + 1)))
        return std::nullopt;
    path.resize(length);
    return std::filesystem::path(path);
}

} // namespace

std::optional<FontFile> find_font(std::string_view family) {
    ComPtr<IDWriteFactory> factory;
    if (FAILED(
            ::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), &factory)))
        return std::nullopt;
    ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(factory->GetSystemFontCollection(&fonts))) return std::nullopt;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(fonts->FindFamilyName(base::widen(family).c_str(), &index, &exists)) || !exists)
        return std::nullopt;
    ComPtr<IDWriteFontFamily> found;
    ComPtr<IDWriteFont> font;
    ComPtr<IDWriteFontFace> face;
    if (FAILED(fonts->GetFontFamily(index, &found)) ||
        FAILED(found->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                           DWRITE_FONT_STYLE_NORMAL, &font)) ||
        FAILED(font->CreateFontFace(&face))) {
        return std::nullopt;
    }
    // Pictor は .ttc の最初の書体だけを読む。2 番目以降の書体は、名前と違う字形になるので使わない。
    if (face->GetIndex() != 0) return std::nullopt;
    auto path = path_of(*face.Get());
    if (!path) return std::nullopt;
    return FontFile{std::move(*path), [font](char32_t codepoint) {
                        BOOL has = FALSE;
                        return SUCCEEDED(font->HasCharacter(codepoint, &has)) && has != FALSE;
                    }};
}

std::vector<std::string> default_fonts() {
    return {"Cascadia Mono", "Consolas", "Lucida Console", "Courier New"};
}

std::vector<std::string> fallback_fonts() {
    return {"BIZ UDGothic",  "MS Gothic",       "Yu Gothic",       "Meiryo",
            "Malgun Gothic", "Microsoft YaHei", "Segoe UI Symbol", "Segoe UI Emoji"};
}

} // namespace velox::render
