// Domain: network
#include "velox/net/http.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <mutex>

namespace velox::net {
namespace {

// CURL と CURLM はどちらも void の別名なので、閉じ方を型で分ける。
struct CloseEasy {
    void operator()(CURL* easy) const noexcept { curl_easy_cleanup(easy); }
};
struct CloseMulti {
    void operator()(CURLM* multi) const noexcept { curl_multi_cleanup(multi); }
};
struct CloseList {
    void operator()(curl_slist* list) const noexcept { curl_slist_free_all(list); }
};

/// 並びの持ち主を libcurl に渡し、伸びたものを受け取り直す。
void append(std::unique_ptr<curl_slist, CloseList>& list, const std::string& line) {
    auto* const longer = curl_slist_append(list.get(), line.c_str());
    if (longer == nullptr) return; // 前のものがそのまま残る
    static_cast<void>(list.release());
    list.reset(longer);
}

struct Receiver {
    CURL* easy = nullptr; // post の easy が持つ
    const std::function<void(const Response&, std::string_view)>* sink = nullptr;
    std::size_t room = 0;
    bool too_large = false;
    Response response;
};

std::size_t on_body(const char* bytes, std::size_t one, std::size_t count, void* to) {
    auto& receiver = *static_cast<Receiver*>(to);
    const std::size_t size = one * count;
    if (size > receiver.room) {
        receiver.too_large = true;
        return 0;
    }
    receiver.room -= size;
    long status = 0;
    curl_easy_getinfo(receiver.easy, CURLINFO_RESPONSE_CODE, &status);
    receiver.response.status = static_cast<int>(status);
    (*receiver.sink)(receiver.response, {bytes, size});
    return size;
}

std::size_t on_header(const char* bytes, std::size_t one, std::size_t count, void* to) {
    auto& response = static_cast<Receiver*>(to)->response;
    const std::string_view line{bytes, one * count};
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos) return line.size();
    std::string name(line.substr(0, colon));
    std::ranges::transform(name, name.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string_view value = line.substr(colon + 1);
    while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
    while (!value.empty() && (value.back() == '\r' || value.back() == '\n' || value.back() == ' '))
        value.remove_suffix(1);
    if (name == "retry-after") response.retry_after = value;
    if (name == "request-id") response.request_id = value;
    return line.size();
}

HttpError error_of(CURLcode code) noexcept {
    switch (code) {
        case CURLE_URL_MALFORMAT:
        case CURLE_UNSUPPORTED_PROTOCOL: return HttpError::BadUrl;
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_RESOLVE_PROXY:
        case CURLE_COULDNT_CONNECT: return HttpError::Offline;
        case CURLE_OPERATION_TIMEDOUT: return HttpError::TimedOut;
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_SSL_CACERT_BADFILE:
        case CURLE_PEER_FAILED_VERIFICATION: return HttpError::Tls;
        default: return HttpError::Broken;
    }
}

} // namespace

std::expected<Response, HttpError> post(
    const Request& request, const base::CancelFlag& cancel,
    const std::function<void(const Response&, std::string_view)>& sink) {
    if (const auto address = parse_url(request.url); !address)
        return std::unexpected(address.error());
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    const std::unique_ptr<CURL, CloseEasy> easy(curl_easy_init());
    const std::unique_ptr<CURLM, CloseMulti> multi(curl_multi_init());
    if (!easy || !multi) return std::unexpected(HttpError::Broken);

    std::unique_ptr<curl_slist, CloseList> headers;
    const auto add = [&](const std::string& line) { append(headers, line); };
    for (const auto& [name, value] : request.headers) add(name + ": " + value);
    add("Expect:"); // 100-continue を待たない

    Receiver receiver{.easy = easy.get(), .sink = &sink, .room = request.max_body, .response = {}};
    auto* const handle = easy.get();
    curl_easy_setopt(handle, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(handle, CURLOPT_POSTFIELDS, request.body.data());
    curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE_LARGE,
                     static_cast<curl_off_t>(request.body.size()));
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, &on_body);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &receiver);
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, &on_header);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &receiver);
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, static_cast<long>(request.idle.count()));

    // easy を multi から外してから、それぞれを閉じる。
    struct Joined {
        CURLM* multi;
        CURL* easy;
        ~Joined() { curl_multi_remove_handle(multi, easy); }
    };
    curl_multi_add_handle(multi.get(), handle);
    const Joined joined{multi.get(), handle};
    for (int running = 1; running > 0;) {
        if (cancel.cancelled()) return std::unexpected(HttpError::Cancelled);
        if (curl_multi_perform(multi.get(), &running) != CURLM_OK ||
            curl_multi_poll(multi.get(), nullptr, 0, running > 0 ? 50 : 0, nullptr) != CURLM_OK)
            return std::unexpected(HttpError::Broken);
    }
    int left = 0;
    const auto* const done = curl_multi_info_read(multi.get(), &left);
    if (receiver.too_large) return std::unexpected(HttpError::TooLarge);
    if (done == nullptr || done->msg != CURLMSG_DONE) return std::unexpected(HttpError::Broken);
    if (done->data.result != CURLE_OK) return std::unexpected(error_of(done->data.result));
    long status = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
    receiver.response.status = static_cast<int>(status);
    return std::move(receiver.response);
}

} // namespace velox::net
