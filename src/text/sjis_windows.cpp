// Domain: text-buffer
#include "sjis.h"
#include "velox/base/unicode.h"
#include "velox/base/wide.h"

#include <windows.h>

#include <algorithm>

namespace velox::text::detail {
namespace {

constexpr UINT kCodePage = 932;

/// 全体が正しければ変換して true。
bool convert(std::string_view bytes, std::string& out) {
    const int size = static_cast<int>(bytes.size());
    const int length =
        ::MultiByteToWideChar(kCodePage, MB_ERR_INVALID_CHARS, bytes.data(), size, nullptr, 0);
    if (length <= 0) return false;
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    ::MultiByteToWideChar(kCodePage, MB_ERR_INVALID_CHARS, bytes.data(), size, wide.data(), length);
    out += base::narrow(wide);
    return true;
}

constexpr bool is_lead(char byte) noexcept {
    const auto value = static_cast<unsigned char>(byte);
    return (value >= 0x81 && value <= 0x9F) || (value >= 0xE0 && value <= 0xFC);
}

} // namespace

void decode_sjis(std::string_view bytes, std::string& out) {
    // 行ごとに変換し、読めない行だけ 1 文字ずつ調べる。
    while (!bytes.empty()) {
        constexpr std::size_t kBlock = 1 << 20;
        std::size_t take = bytes.size();
        if (take > kBlock) {
            const std::size_t cut = bytes.rfind('\n', kBlock);
            take = cut == std::string_view::npos ? bytes.find('\n') : cut;
            take = take == std::string_view::npos ? bytes.size() : take + 1;
        }
        auto block = bytes.substr(0, take);
        bytes.remove_prefix(take);
        if (take <= kBlock && convert(block, out)) continue;
        while (!block.empty()) {
            const std::size_t line_end = std::min(block.find('\n'), block.size() - 1) + 1;
            auto line = block.substr(0, line_end);
            block.remove_prefix(line_end);
            if (line.size() <= kBlock && convert(line, out)) continue;
            while (!line.empty()) {
                const std::size_t length =
                    is_lead(line[0]) && line.size() > 1 && line[1] != '\n' ? 2 : 1;
                if (convert(line.substr(0, length), out)) {
                    line.remove_prefix(length);
                } else {
                    base::append_utf8(out, base::kReplacement);
                    line.remove_prefix(1);
                }
            }
        }
    }
}

std::optional<std::string> encode_sjis(std::string_view utf8) {
    if (utf8.empty()) return std::string();
    const std::wstring wide = base::widen(utf8);
    std::string out;
    std::wstring_view left = wide;
    while (!left.empty()) {
        std::size_t take = std::min<std::size_t>(left.size(), 1 << 20);
        if (take < left.size() && IS_HIGH_SURROGATE(left[take - 1])) --take;
        const auto part = left.substr(0, take);
        left.remove_prefix(take);
        BOOL replaced = FALSE;
        const int size = static_cast<int>(part.size());
        const int length = ::WideCharToMultiByte(kCodePage, WC_NO_BEST_FIT_CHARS, part.data(), size,
                                                 nullptr, 0, nullptr, &replaced);
        if (length <= 0 || replaced) return std::nullopt;
        const std::size_t before = out.size();
        out.resize(before + static_cast<std::size_t>(length));
        ::WideCharToMultiByte(kCodePage, WC_NO_BEST_FIT_CHARS, part.data(), size,
                              out.data() + before, length, nullptr, nullptr);
    }
    return out;
}

} // namespace velox::text::detail
