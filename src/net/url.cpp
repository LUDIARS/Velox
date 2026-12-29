// Domain: network
#include "velox/net/http.h"

#include <algorithm>
#include <charconv>

namespace velox::net {

std::string_view to_string(HttpError error) noexcept {
    switch (error) {
        case HttpError::BadUrl: return "接続先の URL を読めません";
        case HttpError::Insecure: return "暗号化されない http では、外のコンピューターに送れません";
        case HttpError::Offline: return "接続できません。ネットワークと接続先を確かめてください";
        case HttpError::Tls: return "接続先が本物かを確かめられません (証明書の誤り)";
        case HttpError::TimedOut: return "応答が止まったので、待つのをやめました";
        case HttpError::TooLarge: return "応答が大きすぎるので、受け取るのをやめました";
        case HttpError::Cancelled: return "取り消しました";
        case HttpError::Broken: return "通信が途中で切れました";
    }
    return "通信に失敗しました";
}

std::expected<Address, HttpError> parse_url(std::string_view url) {
    Address out;
    if (url.starts_with("https://")) {
        url.remove_prefix(8);
    } else if (url.starts_with("http://")) {
        url.remove_prefix(7);
        out.secure = false;
        out.port = 80;
    } else {
        return std::unexpected(HttpError::BadUrl);
    }
    const bool clean = std::ranges::all_of(url, [](char c) { return c > ' ' && c < 0x7F; });
    const std::size_t slash = std::min(url.find_first_of("/?#"), url.size());
    std::string_view place = url.substr(0, slash);
    if (!clean || place.empty() || place.contains('@') || url.contains('#'))
        return std::unexpected(HttpError::BadUrl);
    // [::1]:8080 のような書き方では、かっこの後のコロンだけが番号の前に付く。
    const std::size_t bracket = place.rfind(']');
    const std::size_t colon = place.rfind(':');
    if (colon != std::string_view::npos && (bracket == std::string_view::npos || colon > bracket)) {
        const std::string_view digits = place.substr(colon + 1);
        const char* const last = digits.data() + digits.size();
        const auto [end, error] = std::from_chars(digits.data(), last, out.port);
        if (error != std::errc{} || end != last || out.port == 0)
            return std::unexpected(HttpError::BadUrl);
        place = place.substr(0, colon);
    }
    if (place.empty()) return std::unexpected(HttpError::BadUrl);
    out.host = place;
    out.path = url.substr(slash);
    if (!out.path.starts_with('/')) out.path.insert(0, "/");
    const bool here = out.host == "localhost" || out.host == "127.0.0.1" || out.host == "[::1]";
    if (!out.secure && !here) return std::unexpected(HttpError::Insecure);
    return out;
}

} // namespace velox::net
