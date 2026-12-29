// Domain: foundation
#include "velox/base/wide.h"

#include "velox/base/unicode.h"

#include <cstdlib>
#include <utility>

namespace velox::base {
namespace {

template <typename Unit>
std::basic_string<Unit> encode_utf16(std::string_view utf8) {
    static_assert(sizeof(Unit) == 2);
    std::basic_string<Unit> out;
    out.reserve(utf8.size());
    while (!utf8.empty()) {
        const auto decoded = decode_utf8(utf8);
        utf8.remove_prefix(decoded.length);
        if (decoded.value < 0x10000) {
            out.push_back(static_cast<Unit>(decoded.value));
        } else {
            out.push_back(static_cast<Unit>(0xD800 + ((decoded.value - 0x10000) >> 10)));
            out.push_back(static_cast<Unit>(0xDC00 + ((decoded.value - 0x10000) & 0x3FF)));
        }
    }
    return out;
}

template <typename Unit>
std::string decode_utf16(std::basic_string_view<Unit> units) {
    static_assert(sizeof(Unit) == 2);
    std::string out;
    out.reserve(units.size() * 3);
    for (std::size_t i = 0; i < units.size(); ++i) {
        char32_t value = static_cast<char16_t>(units[i]);
        if (value >= 0xD800 && value < 0xDC00 && i + 1 < units.size()) {
            const char32_t low = static_cast<char16_t>(units[i + 1]);
            if (low >= 0xDC00 && low < 0xE000) {
                value = 0x10000 + ((value - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        append_utf8(out, value);
    }
    return out;
}

} // namespace

std::u16string to_utf16(std::string_view utf8) { return encode_utf16<char16_t>(utf8); }
std::string from_utf16(std::u16string_view utf16) { return decode_utf16(utf16); }

#ifdef _WIN32
std::wstring widen(std::string_view utf8) { return encode_utf16<wchar_t>(utf8); }
std::string narrow(std::wstring_view wide) { return decode_utf16(wide); }
#endif

std::filesystem::path path_from_utf8(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

std::optional<std::filesystem::path> environment_path(const std::string& name) {
#ifdef _WIN32
    wchar_t* value = nullptr;
    if (_wdupenv_s(&value, nullptr, widen(name).c_str()) != 0 || value == nullptr)
        return std::nullopt;
    std::filesystem::path path(value);
    std::free(
        value); // NOLINT(cppcoreguidelines-no-malloc): _wdupenv_s が malloc で確保する (§C2.2)
#else
    const char* const value = std::getenv(name.c_str());
    if (value == nullptr) return std::nullopt;
    std::filesystem::path path(value);
#endif
    return path.empty() ? std::nullopt : std::optional(std::move(path));
}

} // namespace velox::base
