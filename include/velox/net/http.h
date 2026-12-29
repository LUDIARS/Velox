// Domain: network
// HTTP の POST。応答の中身は届いた分から渡す。Windows は WinHTTP、ほかは libcurl を使う。
#pragma once
#include "velox/base/jobs.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace velox::net {

enum class HttpError : std::uint8_t {
    BadUrl,
    Insecure,  // 暗号化されない通信で、外のコンピューターへ送ろうとした
    Offline,   // 名前を引けない、つながらない
    Tls,       // 相手を確かめられない
    TimedOut,  // idle の間、何も届かない
    TooLarge,  // 応答が max_body を超えた
    Cancelled, // cancel が立った
    Broken,    // 途中で切れた
};
[[nodiscard]] std::string_view to_string(HttpError error) noexcept;

struct Header {
    std::string name, value;
};
struct Request {
    std::string url; // https。http は、このコンピューターの中への通信だけ
    std::vector<Header> headers;
    std::string body;
    std::chrono::seconds idle{120}; // 何も届かないときに待つ長さ
    std::size_t max_body = std::size_t{64} << 20;
};
struct Response {
    int status = 0;
    std::string retry_after; // 同じ名前のヘッダー。無ければ空
    std::string request_id;
};

/// 応答が終わるまで待つ。リダイレクトは追わない。sink
/// は呼び出し側のスレッドで、届いた順に呼ぶ (状態の番号は先に決まっている)。
/// 待っている間も 50ms ごとに cancel を見る。JobPool ではなく専用のスレッドから呼ぶこと。
[[nodiscard]] std::expected<Response, HttpError> post(
    const Request& request, const base::CancelFlag& cancel,
    const std::function<void(const Response& response, std::string_view bytes)>& sink);

/// url を分けたもの。
struct Address {
    bool secure = true;
    std::string host;
    std::uint16_t port = 443;
    std::string path; // / から始まる。問い合わせの部分も含む
};
/// http(s) の URL を分け、外への暗号化されない通信を断る。利用者名の付いた URL も受け付けない。
[[nodiscard]] std::expected<Address, HttpError> parse_url(std::string_view url);

} // namespace velox::net
