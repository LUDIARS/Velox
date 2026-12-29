// Domain: text-buffer
#include "velox/text/encoding.h"

#include "sjis.h"
#include "velox/base/newline.h"
#include "velox/base/unicode.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <atomic>
#include <utility>
#include <vector>

namespace velox::text {
namespace {

constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
constexpr std::string_view kUtf16LeBom = "\xFF\xFE";
constexpr std::string_view kUtf16BeBom = "\xFE\xFF";
constexpr std::size_t kSample = 65536;

constexpr char16_t join(char low, char high) noexcept {
    return static_cast<char16_t>(static_cast<unsigned char>(low) | static_cast<unsigned char>(high)
                                                                       << 8);
}

std::string decode_utf16(std::string_view bytes, bool big_endian) {
    std::u16string units(bytes.size() / 2, u'\0');
    for (std::size_t i = 0; i < units.size(); ++i) {
        const char first = bytes[i * 2];
        const char second = bytes[i * 2 + 1];
        units[i] = big_endian ? join(second, first) : join(first, second);
    }
    std::string out = base::from_utf16(units);
    if (bytes.size() % 2 != 0) base::append_utf8(out, base::kReplacement);
    return out;
}

std::string_view without_bom(std::string_view bytes, Encoding encoding) noexcept {
    const auto bom = encoding == Encoding::Utf16Le   ? kUtf16LeBom
                     : encoding == Encoding::Utf16Be ? kUtf16BeBom
                                                     : std::string_view{};
    return bytes.starts_with(bom) ? bytes.substr(bom.size()) : bytes;
}

std::string decode_part(std::string_view bytes, Encoding encoding) {
    if (encoding == Encoding::Utf16Le || encoding == Encoding::Utf16Be)
        return decode_utf16(bytes, encoding == Encoding::Utf16Be);
    if (is_utf8(encoding)) return std::string(bytes);
    std::string out;
    out.reserve(bytes.size() + bytes.size() / 2);
    detail::decode_sjis(bytes, out);
    return out;
}

} // namespace

std::string_view to_string(Encoding encoding) noexcept {
    switch (encoding) {
        case Encoding::Utf8: return "UTF-8";
        case Encoding::Utf8Bom: return "UTF-8 (BOM)";
        case Encoding::ShiftJis: return "Shift_JIS";
        case Encoding::Utf16Le: return "UTF-16 LE";
        case Encoding::Utf16Be: return "UTF-16 BE";
    }
    std::unreachable();
}

std::string_view to_string(LineEnding ending) noexcept {
    return ending == LineEnding::CrLf ? "CRLF" : "LF";
}

std::string_view to_string(EncodingError error) noexcept {
    switch (error) {
        case EncodingError::Unrepresentable: return "この文字コードでは表せない文字があります";
        case EncodingError::Cancelled: return "変換を中止しました";
    }
    std::unreachable();
}

Encoding detect_encoding(std::string_view bytes) noexcept {
    if (bytes.starts_with(kUtf8Bom)) return Encoding::Utf8Bom;
    if (bytes.starts_with(kUtf16LeBom)) return Encoding::Utf16Le;
    if (bytes.starts_with(kUtf16BeBom)) return Encoding::Utf16Be;
    const auto sample = bytes.substr(0, kSample);
    const std::size_t invalid = base::find_invalid_utf8(sample);
    // 見本の終わりで文字が切れただけなら、不正とはみなさない。
    const bool cut = sample.size() < bytes.size() && invalid != std::string_view::npos &&
                     sample.size() - invalid < 4 &&
                     base::decode_utf8(bytes.substr(invalid, 4)).valid;
    return invalid == std::string_view::npos || cut ? Encoding::Utf8 : Encoding::ShiftJis;
}

LineEnding detect_line_ending(std::string_view bytes) noexcept {
    const auto sample = bytes.substr(0, kSample);
    const std::size_t at = base::find_newline(sample);
    if (at == base::kNotFound) {
#ifdef _WIN32
        return LineEnding::CrLf;
#else
        return LineEnding::Lf;
#endif
    }
    const bool wide = bytes.starts_with(kUtf16LeBom) || bytes.starts_with(kUtf16BeBom);
    const std::size_t back = wide ? 2 : 1;
    return at >= back && sample[at - back] == '\r' ? LineEnding::CrLf : LineEnding::Lf;
}

std::string decode(std::string_view bytes, Encoding encoding) {
    return decode_part(without_bom(bytes, encoding), encoding);
}

std::size_t safe_cut(std::string_view bytes, Encoding encoding, std::size_t limit) noexcept {
    if (limit >= bytes.size()) return bytes.size();
    if (encoding == Encoding::Utf16Le || encoding == Encoding::Utf16Be) {
        std::size_t cut = limit & ~std::size_t{1};
        if (cut + 1 >= bytes.size()) return bytes.size(); // 最後の半端な 1 バイトも一緒に渡す
        const auto high =
            static_cast<unsigned char>(bytes[encoding == Encoding::Utf16Le ? cut + 1 : cut]);
        if (cut >= 2 && high >= 0xDC && high < 0xE0) cut -= 2; // サロゲートの後半から始めない
        return cut;
    }
    // CP932 の 2 バイト目に '\n' は現れないので、改行の直後が必ず切れ目になる。
    const std::size_t newline = base::find_newline(bytes.substr(limit));
    return newline == base::kNotFound ? bytes.size() : limit + newline + 1;
}

std::expected<std::string, EncodingError> decode_parallel(std::string_view bytes, Encoding encoding,
                                                          base::JobPool& pool,
                                                          const base::CancelFlag& cancel) {
    constexpr std::size_t kPart = 1 << 20;
    const auto body = without_bom(bytes, encoding);
    std::vector<std::size_t> cuts{0};
    while (cuts.back() < body.size()) cuts.push_back(safe_cut(body, encoding, cuts.back() + kPart));
    std::vector<std::string> parts(cuts.size() - 1);
    pool.parallel_for(parts.size(), base::Priority::Normal, [&](std::size_t i) {
        if (!cancel.cancelled())
            parts[i] = decode_part(body.substr(cuts[i], cuts[i + 1] - cuts[i]), encoding);
    });
    if (cancel.cancelled()) return std::unexpected(EncodingError::Cancelled);
    std::size_t total = 0;
    for (const auto& part : parts) total += part.size();
    std::string out;
    out.reserve(total);
    for (const auto& part : parts) out += part;
    return out;
}

std::expected<std::string, EncodingError> encode(std::string_view utf8, Encoding encoding) {
    if (is_utf8(encoding)) return std::string(utf8);
    if (encoding == Encoding::ShiftJis) {
        auto bytes = detail::encode_sjis(utf8);
        if (!bytes) return std::unexpected(EncodingError::Unrepresentable);
        return std::move(*bytes);
    }
    const bool big_endian = encoding == Encoding::Utf16Be;
    std::string out(big_endian ? kUtf16BeBom : kUtf16LeBom);
    for (const char16_t unit : base::to_utf16(utf8)) {
        const char low = static_cast<char>(unit & 0xFF);
        const char high = static_cast<char>(unit >> 8);
        out.push_back(big_endian ? high : low);
        out.push_back(big_endian ? low : high);
    }
    return out;
}

} // namespace velox::text
