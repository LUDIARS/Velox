// Domain: network
// テスト用の小さな HTTP サーバー。このコンピューターの中だけで待ち、1 つずつ応える。
#pragma once
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace velox::net::testing {

struct Exchange {
    std::string head; // 要求の行とヘッダー
    std::string body;
};
struct Part {
    std::string bytes;
    std::chrono::milliseconds before{0}; // 送る前に待つ長さ
};

/// Thread-safety: seen だけは、サーバーのスレッドと使う側の両方から触るので mutex_ で守る。
class Server {
public:
    using Answer = std::function<std::vector<Part>(const Exchange&)>;

    explicit Server(Answer answer) : answer_(std::move(answer)) {
#ifdef _WIN32
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
#endif
        listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(address);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): ソケットの API の形 (§C2.5)
        ::bind(listener_, reinterpret_cast<const sockaddr*>(&address), size);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): ソケットの API の形 (§C2.5)
        ::getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &size);
        ::listen(listener_, 4);
        port_ = ntohs(address.sin_port);
        thread_ = std::thread([this] { serve(); });
    }
    ~Server() {
        // accept を起こすために、自分でつないで空のまま切る。
        stopping_ = true;
        const auto knock = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port_);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): ソケットの API の形 (§C2.5)
        ::connect(knock, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
        close(knock);
        thread_.join();
        close(listener_);
#ifdef _WIN32
        WSACleanup();
#endif
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    [[nodiscard]] std::string url() const { return "http://127.0.0.1:" + std::to_string(port_); }
    [[nodiscard]] std::vector<Exchange> seen() const {
        const std::scoped_lock lock(mutex_);
        return seen_;
    }

private:
#ifdef _WIN32
    using Socket = SOCKET;
    static void close(Socket socket) { ::closesocket(socket); }
    static constexpr int kSend = 0;
#else
    using Socket = int;
    static void close(Socket socket) { ::close(socket); }
    static constexpr int kSend = MSG_NOSIGNAL;
#endif

    void serve() {
        while (true) {
            const auto peer = ::accept(listener_, nullptr, nullptr);
            if (stopping_) {
                close(peer);
                return;
            }
            const auto exchange = receive(peer);
            {
                const std::scoped_lock lock(mutex_);
                seen_.push_back(exchange);
            }
            for (const auto& part : answer_(exchange)) {
                std::this_thread::sleep_for(part.before);
                if (::send(peer, part.bytes.data(), static_cast<int>(part.bytes.size()), kSend) < 0)
                    break;
            }
            close(peer);
        }
    }
    static Exchange receive(Socket peer) {
        std::string all;
        std::size_t head = std::string::npos;
        std::size_t wanted = 0;
        while (head == std::string::npos || all.size() < head + 4 + wanted) {
            std::array<char, 4096> buffer{};
            const auto got = ::recv(peer, buffer.data(), static_cast<int>(buffer.size()), 0);
            if (got <= 0) break;
            all.append(buffer.data(), static_cast<std::size_t>(got));
            if (head != std::string::npos) continue;
            head = all.find("\r\n\r\n");
            if (head == std::string::npos) continue;
            std::string lower = all.substr(0, head);
            std::ranges::transform(lower, lower.begin(), [](char c) {
                return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
            });
            if (const auto at = lower.find("content-length:"); at != std::string::npos) {
                const std::size_t first = lower.find_first_not_of(' ', at + 15);
                std::from_chars(lower.data() + std::min(first, lower.size()),
                                lower.data() + lower.size(), wanted);
            }
        }
        if (head == std::string::npos) return {};
        return {all.substr(0, head), all.substr(head + 4)};
    }

    Answer answer_;
    Socket listener_{};
    std::uint16_t port_ = 0;
    std::atomic<bool> stopping_ = false;
    mutable std::mutex mutex_; // seen_ を守る
    std::vector<Exchange> seen_;
    std::thread thread_;
};

} // namespace velox::net::testing
