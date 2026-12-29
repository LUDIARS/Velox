// Domain: network
#include "velox/net/http.h"

#include "velox/base/wide.h"

#include <windows.h>
#include <winhttp.h>

#include <condition_variable>
#include <mutex>
#include <utility>
#include <vector>

namespace velox::net {
namespace {

/// Thread-safety: 使うスレッドと WinHTTP のスレッドの両方から触る。mutex が残りのすべてを守る。
struct Signal {
    std::mutex mutex;
    std::condition_variable changed;
    DWORD status = 0; // 届いた知らせ。0 ならまだ
    DWORD value = 0;  // 知らせに付いた数
    bool certificate = false;
    bool closed = false;
};

void CALLBACK on_status(HINTERNET, DWORD_PTR context, DWORD status, void* information,
                        DWORD length) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): 渡した値をそのまま戻す (§C2.5)
    auto* const signal = reinterpret_cast<Signal*>(context);
    if (signal == nullptr) return;
    const std::scoped_lock lock(signal->mutex);
    switch (status) {
        case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: signal->closed = true; break;
        case WINHTTP_CALLBACK_STATUS_SECURE_FAILURE: signal->certificate = true; return;
        case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
            signal->value = *static_cast<const DWORD*>(information);
            signal->status = status;
            break;
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
            signal->value = length;
            signal->status = status;
            break;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
            signal->value = static_cast<const WINHTTP_ASYNC_RESULT*>(information)->dwError;
            signal->status = status;
            break;
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: signal->status = status; break;
        default: return;
    }
    signal->changed.notify_all();
}

HttpError error_of(DWORD code, bool certificate) noexcept {
    if (certificate) return HttpError::Tls;
    switch (code) {
        case ERROR_WINHTTP_INVALID_URL:
        case ERROR_WINHTTP_UNRECOGNIZED_SCHEME: return HttpError::BadUrl;
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        case ERROR_WINHTTP_CANNOT_CONNECT: return HttpError::Offline;
        case ERROR_WINHTTP_TIMEOUT: return HttpError::TimedOut;
        case ERROR_WINHTTP_SECURE_FAILURE: return HttpError::Tls;
        default: return HttpError::Broken;
    }
}

struct Handle {
    HINTERNET value = nullptr;
    explicit Handle(HINTERNET opened) : value(opened) {}
    ~Handle() {
        if (value != nullptr) WinHttpCloseHandle(value);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

/// 1 つの要求。閉じるときは、WinHTTP が signal をもう触らなくなるまで待つ。
struct Exchange {
    HINTERNET request = nullptr;
    Signal signal;
    bool watched = false;

    Exchange() = default;
    Exchange(const Exchange&) = delete;
    Exchange& operator=(const Exchange&) = delete;
    ~Exchange() {
        if (request == nullptr) return;
        WinHttpCloseHandle(request);
        if (!watched) return;
        std::unique_lock lock(signal.mutex);
        signal.changed.wait(lock, [this] { return signal.closed; });
    }

    /// started の結果を待つ。wanted の知らせが届いたら、付いてきた数。
    std::expected<DWORD, HttpError> wait(BOOL started, DWORD wanted,
                                         const base::CancelFlag& cancel) {
        if (!started) return std::unexpected(error_of(GetLastError(), false));
        std::unique_lock lock(signal.mutex);
        while (signal.status == 0) {
            if (cancel.cancelled()) return std::unexpected(HttpError::Cancelled);
            signal.changed.wait_for(lock, std::chrono::milliseconds(50));
        }
        const DWORD got = std::exchange(signal.status, 0);
        if (got != wanted) return std::unexpected(error_of(signal.value, signal.certificate));
        return signal.value;
    }
};

std::string header(HINTERNET request, const wchar_t* name) {
    std::wstring value(256, L'\0');
    auto bytes = static_cast<DWORD>(value.size() * sizeof(wchar_t));
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, value.data(), &bytes,
                             WINHTTP_NO_HEADER_INDEX))
        return {};
    value.resize(bytes / sizeof(wchar_t));
    return base::narrow(value);
}

} // namespace

std::expected<Response, HttpError> post(
    const Request& request, const base::CancelFlag& cancel,
    const std::function<void(const Response&, std::string_view)>& sink) {
    const auto address = parse_url(request.url);
    if (!address) return std::unexpected(address.error());
    if (request.body.size() > MAXDWORD) return std::unexpected(HttpError::TooLarge);
    const auto failed = [] { return std::unexpected(error_of(GetLastError(), false)); };

    const Handle session(WinHttpOpen(L"Velox", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS,
                                     WINHTTP_FLAG_ASYNC));
    if (session.value == nullptr) return failed();
    constexpr int kSecond = 1000;
    WinHttpSetTimeouts(session.value, 15 * kSecond, 15 * kSecond, 60 * kSecond,
                       static_cast<int>(request.idle.count()) * kSecond);
    const Handle connection(
        WinHttpConnect(session.value, base::widen(address->host).c_str(), address->port, 0));
    if (connection.value == nullptr) return failed();

    // WinHTTP が裏で触る場所なので、exchange より先に作り、後に消す。
    std::string body = request.body; // WinHTTP は書き換えられる場所を求める
    std::vector<char> buffer;
    Exchange exchange;
    exchange.request =
        WinHttpOpenRequest(connection.value, L"POST", base::widen(address->path).c_str(), nullptr,
                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                           address->secure ? WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE
                                           : WINHTTP_FLAG_ESCAPE_DISABLE);
    if (exchange.request == nullptr) return failed();
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): 知らせに付ける (§C2.5)
    auto context = reinterpret_cast<DWORD_PTR>(&exchange.signal);
    if (!WinHttpSetOption(exchange.request, WINHTTP_OPTION_CONTEXT_VALUE, &context,
                          sizeof(context)))
        return failed();
    if (WinHttpSetStatusCallback(exchange.request, &on_status,
                                 WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
                                     WINHTTP_CALLBACK_FLAG_HANDLES |
                                     WINHTTP_CALLBACK_FLAG_SECURE_FAILURE,
                                 0) == WINHTTP_INVALID_STATUS_CALLBACK)
        return failed();
    exchange.watched = true;
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(exchange.request, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof(never));

    std::wstring headers;
    for (const auto& [name, value] : request.headers)
        headers += base::widen(name) + L": " + base::widen(value) + L"\r\n";
    const auto size = static_cast<DWORD>(body.size());
    auto step = exchange.wait(
        WinHttpSendRequest(exchange.request, headers.c_str(), static_cast<DWORD>(headers.size()),
                           body.data(), size, size, context),
        WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, cancel);
    if (!step) return std::unexpected(step.error());
    step = exchange.wait(WinHttpReceiveResponse(exchange.request, nullptr),
                         WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE, cancel);
    if (!step) return std::unexpected(step.error());

    DWORD status = 0;
    DWORD status_size = sizeof(status);
    if (!WinHttpQueryHeaders(
            exchange.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX))
        return failed();
    Response response{.status = static_cast<int>(status),
                      .retry_after = header(exchange.request, L"retry-after"),
                      .request_id = header(exchange.request, L"request-id")};

    std::size_t room = request.max_body;
    while (true) {
        step = exchange.wait(WinHttpQueryDataAvailable(exchange.request, nullptr),
                             WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE, cancel);
        if (!step) return std::unexpected(step.error());
        if (*step == 0) return response;
        if (*step > room) return std::unexpected(HttpError::TooLarge);
        room -= *step;
        buffer.resize(*step);
        step = exchange.wait(WinHttpReadData(exchange.request, buffer.data(),
                                             static_cast<DWORD>(buffer.size()), nullptr),
                             WINHTTP_CALLBACK_STATUS_READ_COMPLETE, cancel);
        if (!step) return std::unexpected(step.error());
        if (*step == 0) return response;
        sink(response, {buffer.data(), *step});
    }
}

} // namespace velox::net
