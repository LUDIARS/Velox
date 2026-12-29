// Domain: lsp
#include "velox/lsp/protocol.h"

#include "velox/base/unicode.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace velox::lsp {
namespace {

constexpr std::size_t kMostHeader = 4096;

bool same_word(std::string_view a, std::string_view b) {
    return std::ranges::equal(
        a, b, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

/// 見出しに書かれた本文の長さ。
std::optional<std::size_t> body_length(std::string_view header) {
    while (!header.empty()) {
        const std::size_t end = std::min(header.find("\r\n"), header.size());
        const std::string_view line = header.substr(0, end);
        header.remove_prefix(std::min(end + 2, header.size()));
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos || !same_word(line.substr(0, colon), "Content-Length"))
            continue;
        const std::string_view digits = trimmed(line.substr(colon + 1));
        std::size_t length = 0;
        const auto [stop, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), length);
        if (error == std::errc() && stop == digits.data() + digits.size() && length <= kMostBody)
            return length;
        return std::nullopt;
    }
    return std::nullopt;
}

bool plain(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           std::string_view("-._~/").contains(c);
}

int hex(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/// at から始まる 1 文字のバイト数。
std::size_t character(std::string_view line, std::size_t at) {
    std::size_t length = 1;
    while (at + length < line.size() && length < 4 &&
           (static_cast<unsigned char>(line[at + length]) & 0xC0U) == 0x80U)
        ++length;
    return length;
}

} // namespace

std::string framed(std::string_view body) {
    return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + std::string(body);
}

std::optional<std::string> Frames::next() {
    if (broken_) return std::nullopt;
    const std::size_t blank = waiting_.find("\r\n\r\n");
    if (blank == std::string::npos || blank > kMostHeader) {
        broken_ = waiting_.size() > kMostHeader;
        return std::nullopt;
    }
    const auto length = body_length(std::string_view(waiting_).substr(0, blank));
    if (!length) {
        broken_ = true;
        return std::nullopt;
    }
    if (waiting_.size() - (blank + 4) < *length) return std::nullopt;
    std::string body = waiting_.substr(blank + 4, *length);
    waiting_.erase(0, blank + 4 + *length);
    return body;
}

std::string to_uri(const std::filesystem::path& path) {
    const auto generic = path.generic_u8string();
    std::string out = "file://";
    if (!generic.starts_with(u8'/')) out += '/'; // Windows の C:/...
    if (generic.starts_with(u8"//")) out = "file:";
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    for (const char8_t unit : generic) {
        const char c = static_cast<char>(unit);
        const auto byte = static_cast<unsigned char>(c);
        if (plain(c))
            out += c;
        else
            (out += '%').append({kDigits[byte >> 4U], kDigits[byte & 15U]});
    }
    return out;
}

std::optional<std::filesystem::path> from_uri(std::string_view uri) {
    constexpr std::string_view kScheme = "file://";
    if (!uri.starts_with(kScheme)) return std::nullopt;
    uri.remove_prefix(kScheme.size());
    if (uri.starts_with("localhost/")) uri.remove_prefix(9);
    std::string path;
    for (std::size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] != '%') {
            path += uri[i];
            continue;
        }
        const int high = i + 2 < uri.size() ? hex(uri[i + 1]) : -1;
        const int low = i + 2 < uri.size() ? hex(uri[i + 2]) : -1;
        if (high < 0 || low < 0) return std::nullopt;
        path += static_cast<char>(high * 16 + low);
        i += 2;
    }
    if (path.contains('\0') || path.empty()) return std::nullopt;
    if (path[0] != '/') return base::path_from_utf8("//" + path); // 別のコンピューター
    if (path.size() > 2 && path[2] == ':') path.erase(0, 1);      // /C:/... は C:/...
    return base::path_from_utf8(path);
}

std::size_t to_column(std::string_view line, std::size_t byte, Columns columns) {
    byte = std::min(byte, line.size());
    if (columns == Columns::Utf8) return byte;
    std::size_t column = 0;
    for (std::size_t at = 0; at < byte;) {
        const std::size_t length = character(line, at);
        column += length == 4 ? 2 : 1;
        at += length;
    }
    return column;
}

std::size_t from_column(std::string_view line, std::size_t column, Columns columns) {
    if (columns == Columns::Utf8) return std::min(column, line.size());
    std::size_t at = 0;
    while (at < line.size() && column > 0) {
        const std::size_t length = character(line, at);
        const std::size_t units = length == 4 ? 2 : 1;
        if (units > column) break;
        column -= units;
        at += length;
    }
    return at;
}

} // namespace velox::lsp
