// Domain: network
#include "server.h"
#include "velox/net/http.h"

#include <lapilli/test/check.hpp>

#include <atomic>

using namespace velox;
using namespace std::chrono_literals;

LAPILLI_TEST("URL を分け、外への暗号化されない通信を断る") {
    const auto plain = net::parse_url("https://api.example.com/v1/messages?a=1");
    LAPILLI_CHECK(plain && plain->secure && plain->host == "api.example.com" &&
                  plain->port == 443 && plain->path == "/v1/messages?a=1");
    const auto local = net::parse_url("http://[::1]:8080");
    LAPILLI_CHECK(local && !local->secure && local->host == "[::1]" && local->port == 8080 &&
                  local->path == "/");
    LAPILLI_CHECK(net::parse_url("http://example.com/").error() == net::HttpError::Insecure);
    LAPILLI_CHECK(net::parse_url("http://localhost.example.com/").error() ==
                  net::HttpError::Insecure);
    for (const char* bad : {"", "ftp://a", "https://", "https://a b/", "https://u@h/",
                            "https://h:0/", "https://h:99999/", "https://h:1x/", "https://:1/"})
        LAPILLI_CHECK(net::parse_url(bad).error() == net::HttpError::BadUrl);
}

LAPILLI_TEST("送った中身がそのまま届き、応答は届いた分から渡る") {
    net::testing::Server server([](const net::testing::Exchange&) {
        return std::vector<net::testing::Part>{
            {"HTTP/1.1 200 OK\r\nRequest-Id: r1\r\nContent-Length: 6\r\n\r\nabc", 0ms},
            {"def", 150ms}};
    });
    std::vector<std::string> parts;
    const std::string body = "{\"text\":\"日本語\"}";
    const auto response = net::post(
        {.url = server.url() + "/v1/x", .headers = {{"X-Api-Key", "secret"}}, .body = body}, {},
        [&](const net::Response& head, std::string_view bytes) {
            LAPILLI_CHECK_EQ(head.status, 200);
            parts.emplace_back(bytes);
        });
    LAPILLI_CHECK(response && response->status == 200 && response->request_id == "r1");
    LAPILLI_CHECK(parts == (std::vector<std::string>{"abc", "def"}));
    const auto seen = server.seen();
    LAPILLI_CHECK(seen.size() == 1 && seen[0].body == body &&
                  seen[0].head.starts_with("POST /v1/x HTTP/1.1") &&
                  seen[0].head.contains("X-Api-Key: secret"));
}

LAPILLI_TEST("リダイレクトを追わず、誤りの応答も中身ごと渡す") {
    net::testing::Server server([](const net::testing::Exchange&) {
        return std::vector<net::testing::Part>{
            {"HTTP/1.1 307 Moved\r\nLocation: /other\r\nRetry-After: 7\r\n"
             "Content-Length: 2\r\n\r\nno",
             0ms}};
    });
    std::string body;
    const auto response =
        net::post({.url = server.url(), .headers = {}, .body = "x"}, {},
                  [&](const net::Response&, std::string_view bytes) { body += bytes; });
    LAPILLI_CHECK(response && response->status == 307 && response->retry_after == "7");
    LAPILLI_CHECK(body == "no" && server.seen().size() == 1);
}

LAPILLI_TEST("待っている間に取り消せる。大きすぎる応答と、つながらない相手も伝える") {
    net::testing::Server server([](const net::testing::Exchange& exchange) {
        if (exchange.body == "large")
            return std::vector<net::testing::Part>{
                {"HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" + std::string(5000, 'x'), 0ms}};
        return std::vector<net::testing::Part>{{"HTTP/1.1 200 OK\r\n\r\n", 0ms}, {"late", 600ms}};
    });
    const base::CancelFlag cancel;
    std::thread later([&] {
        std::this_thread::sleep_for(150ms);
        cancel.cancel();
    });
    const auto started = std::chrono::steady_clock::now();
    const auto stopped = net::post({.url = server.url(), .headers = {}, .body = "wait"}, cancel,
                                   [](const net::Response&, std::string_view) {});
    const auto spent = std::chrono::steady_clock::now() - started;
    later.join();
    LAPILLI_CHECK(stopped.error() == net::HttpError::Cancelled && spent < 500ms);
    const auto large = net::post(
        {.url = server.url(), .headers = {}, .body = "large", .idle = 5s, .max_body = 1000}, {},
        [](const net::Response&, std::string_view) {});
    LAPILLI_CHECK(large.error() == net::HttpError::TooLarge);
    const auto nobody = net::post({.url = "http://127.0.0.1:1/", .headers = {}, .body = {}}, {},
                                  [](const net::Response&, std::string_view) {});
    LAPILLI_CHECK(nobody.error() == net::HttpError::Offline);
}
