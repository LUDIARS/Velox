// Domain: ai
#include "velox/ai/client.h"

#include "velox/ai/sse.h"
#include "wire.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <thread>
#include <utility>

namespace velox::ai {
namespace detail {

std::string string_at(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

std::int64_t number_at(const Json& object, const char* key) {
    if (!object.is_object()) return 0;
    const auto found = object.find(key);
    return found != object.end() && found->is_number() ? found->get<std::int64_t>() : 0;
}

Json object_at(const Json& object, const char* key) {
    if (!object.is_object()) return Json::object();
    const auto found = object.find(key);
    return found != object.end() && found->is_object() ? *found : Json::object();
}

Error error_of(const net::Response& response, std::string_view body) {
    const auto json = Json::parse(body, nullptr, false);
    const auto inside = json.is_object() && json.contains("error") ? json["error"] : Json();
    std::string detail =
        inside.is_string() ? inside.get<std::string>() : string_at(inside, "message");
    if (detail.size() > 400) detail.resize(400);
    const int status = response.status;
    const ErrorKind kind = status == 401 || status == 403                    ? ErrorKind::Key
                           : status == 429 || status == 529 || status == 503 ? ErrorKind::Busy
                           : status >= 500                                   ? ErrorKind::Server
                                                                             : ErrorKind::Request;
    std::string text = std::string(to_string(kind)) + " (" + std::to_string(status) + ")";
    if (!detail.empty()) text += ": " + detail;
    return {kind, std::move(text)};
}

} // namespace detail

namespace {

using detail::Json;

struct Failure {
    Error error;
    std::string retry_after;
    bool again = false; // やり直してよいか
};

template <class Wire>
std::expected<Reply, Failure> once(const Endpoint& endpoint, const Prompt& prompt,
                                   const base::CancelFlag& cancel,
                                   const std::function<void(std::string_view)>& text) {
    Wire wire;
    SseParser parser;
    std::string failed; // 2xx でない応答の中身
    std::optional<Error> error;
    bool shown = false;
    const auto on_event = [&](std::string_view, std::string_view data) {
        if (error || data == "[DONE]") return;
        const auto event = Json::parse(data, nullptr, false);
        if (!event.is_object()) return;
        auto step = wire.read(event);
        error = std::move(step.error);
        if (!step.text.empty()) {
            shown = true;
            text(step.text);
        }
    };
    const auto response = net::post(Wire::request(endpoint, prompt), cancel,
                                    [&](const net::Response& head, std::string_view bytes) {
                                        constexpr std::size_t kMostDetail = 65536;
                                        if (head.status / 100 == 2)
                                            parser.feed(bytes, on_event);
                                        else if (failed.size() < kMostDetail)
                                            failed += bytes;
                                    });
    if (!response) {
        const bool cancelled = response.error() == net::HttpError::Cancelled;
        return std::unexpected(Failure{{cancelled ? ErrorKind::Cancelled : ErrorKind::Network,
                                        std::string(net::to_string(response.error()))},
                                       {},
                                       response.error() == net::HttpError::Broken && !shown});
    }
    if (response->status / 100 != 2) {
        auto bad = detail::error_of(*response, failed);
        const bool again = bad.kind == ErrorKind::Busy || bad.kind == ErrorKind::Server;
        return std::unexpected(Failure{std::move(bad), response->retry_after, again});
    }
    parser.feed("\n\n", on_event); // 最後の空行を省くサーバーがある
    if (error)
        return std::unexpected(Failure{*error, {}, error->kind == ErrorKind::Busy && !shown});
    auto reply = wire.finish();
    if (!reply) return std::unexpected(Failure{std::move(reply.error()), {}, false});
    return std::move(*reply);
}

/// 待つ長さ。相手が決めていればそれに従うが、長すぎるなら待たない。
std::optional<std::chrono::milliseconds> delay(const std::string& retry_after, int attempt) {
    int seconds = 0;
    const char* const last = retry_after.data() + retry_after.size();
    if (!retry_after.empty() &&
        std::from_chars(retry_after.data(), last, seconds).ec == std::errc{}) {
        if (seconds > 20) return std::nullopt;
        return std::chrono::seconds(std::max(seconds, 1));
    }
    return std::chrono::milliseconds(800 << attempt);
}

} // namespace

std::string_view to_string(ErrorKind kind) noexcept {
    switch (kind) {
        case ErrorKind::Network: return "通信に失敗しました";
        case ErrorKind::Key: return "API キーを受け付けてもらえませんでした";
        case ErrorKind::Busy: return "混んでいるか、使える量の上限に達しました";
        case ErrorKind::Request: return "頼み方を受け付けてもらえませんでした";
        case ErrorKind::Server: return "AI の側で不具合が起きました";
        case ErrorKind::Unreadable: return "答えを読めませんでした";
        case ErrorKind::Cancelled: return "取り消しました";
    }
    return "失敗しました";
}

std::expected<Reply, Error> ask(const Endpoint& endpoint, const Prompt& prompt,
                                const base::CancelFlag& cancel,
                                const std::function<void(std::string_view)>& text) {
    for (int attempt = 0;; ++attempt) {
        auto reply = endpoint.api == Api::Claude
                         ? once<detail::ClaudeWire>(endpoint, prompt, cancel, text)
                         : once<detail::OpenAiWire>(endpoint, prompt, cancel, text);
        if (reply) return std::move(*reply);
        constexpr int kRetries = 2;
        const auto wait = delay(reply.error().retry_after, attempt);
        if (!reply.error().again || attempt == kRetries || !wait)
            return std::unexpected(std::move(reply.error().error));
        const auto until = std::chrono::steady_clock::now() + *wait;
        while (std::chrono::steady_clock::now() < until) {
            if (cancel.cancelled())
                return std::unexpected(
                    Error{ErrorKind::Cancelled, std::string(to_string(ErrorKind::Cancelled))});
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
}

} // namespace velox::ai
