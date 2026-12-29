// Domain: platform
// UNIX ドメインソケットでの受け渡し。利用者だけのフォルダーに置く。
#include "open_request.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <array>
#include <cstring>
#include <thread>
#include <utility>

namespace velox::platform {
namespace {

constexpr int kPatience = 5000; // 相手の返事を待つ時間 (ミリ秒)

/// Thread-safety: externally-synchronized
class Descriptor {
public:
    explicit Descriptor(int value = -1) noexcept : value_(value) {}
    ~Descriptor() {
        if (value_ >= 0) ::close(value_);
    }
    Descriptor(Descriptor&& other) noexcept : value_(std::exchange(other.value_, -1)) {}
    Descriptor& operator=(Descriptor&& other) noexcept {
        std::swap(value_, other.value_);
        return *this;
    }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    [[nodiscard]] int get() const noexcept { return value_; }

private:
    int value_;
};

/// 利用者だけが使えるフォルダーが無ければ空。
std::filesystem::path socket_path() {
    const auto folder = base::environment_path("XDG_RUNTIME_DIR");
    return folder ? *folder / "velox.sock" : std::filesystem::path{};
}

std::optional<sockaddr_un> address_of(const std::filesystem::path& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.native().size() >= sizeof(address.sun_path)) return std::nullopt;
    std::memcpy(address.sun_path, path.c_str(), path.native().size() + 1);
    return address;
}

const sockaddr* as_address(const sockaddr_un& address) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): ソケットの API の形 (§C2.5)
    return reinterpret_cast<const sockaddr*>(&address);
}

/// 読めるようになるまで待つ。stop に何か届いたら false。
bool wait_readable(int descriptor, int stop, int patience) {
    std::array<pollfd, 2> all{{{descriptor, POLLIN, 0}, {stop, POLLIN, 0}}};
    return ::poll(all.data(), stop < 0 ? 1 : 2, patience) > 0 && all[1].revents == 0;
}

bool send_all(int descriptor, std::string_view bytes) {
    while (!bytes.empty()) {
        const auto sent = ::send(descriptor, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (sent <= 0) return false;
        bytes.remove_prefix(static_cast<std::size_t>(sent));
    }
    return true;
}

std::string receive(int descriptor, int stop, std::string_view ending) {
    std::string message;
    std::array<char, 4096> buffer{};
    while (!message.ends_with(ending) && message.size() < kLongestRequest) {
        if (!wait_readable(descriptor, stop, kPatience)) return {};
        const auto got = ::recv(descriptor, buffer.data(), buffer.size(), 0);
        if (got <= 0) return {};
        message.append(buffer.data(), static_cast<std::size_t>(got));
    }
    return message;
}

} // namespace

bool hand_over(const OpenRequest& request) {
    const auto address = address_of(socket_path());
    if (!address || !sendable(request)) return false;
    const Descriptor peer(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (peer.get() < 0 || ::connect(peer.get(), as_address(*address), sizeof(*address)) != 0)
        return false;
    return send_all(peer.get(), to_message(request)) &&
           receive(peer.get(), -1, kAccepted) == kAccepted;
}

struct RequestListener::Impl {
    std::function<void(OpenRequest)> received;
    std::array<Descriptor, 2> stop;
    Descriptor lock, server;
    std::filesystem::path path;
    std::thread thread;

    void run() const {
        while (wait_readable(server.get(), stop[0].get(), -1)) {
            const Descriptor peer(::accept4(server.get(), nullptr, nullptr, SOCK_CLOEXEC));
            if (peer.get() < 0) continue;
            if (auto request = parse_message(receive(peer.get(), stop[0].get(), "\n\n"))) {
                static_cast<void>(send_all(peer.get(), kAccepted));
                received(std::move(*request));
            }
        }
    }
    /// 受けられるようにする。ほかの Velox が受けていれば false。
    bool open() {
        path = socket_path();
        const auto address = address_of(path);
        if (!address) return false;
        // 前の Velox が急に終わって残したソケットかどうかは、鍵を取れるかで見分ける。
        auto lock_path = path;
        lock_path += ".lock";
        lock = Descriptor(::open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600));
        if (lock.get() < 0 || ::flock(lock.get(), LOCK_EX | LOCK_NB) != 0) return false;
        ::unlink(path.c_str());
        server = Descriptor(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
        std::array<int, 2> pair{};
        if (server.get() < 0 || ::bind(server.get(), as_address(*address), sizeof(*address)) != 0 ||
            ::listen(server.get(), 8) != 0 || ::pipe2(pair.data(), O_CLOEXEC) != 0)
            return false;
        stop = {Descriptor(pair[0]), Descriptor(pair[1])};
        return true;
    }
};

RequestListener::RequestListener(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

std::unique_ptr<RequestListener> RequestListener::claim() {
    auto impl = std::make_unique<Impl>();
    if (!impl->open()) return nullptr;
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): 非公開のコンストラクター (§C2.2)
    return std::unique_ptr<RequestListener>(new RequestListener(std::move(impl)));
}

void RequestListener::start(std::function<void(OpenRequest)> received) {
    impl_->received = std::move(received);
    impl_->thread = std::thread([impl = impl_.get()] { impl->run(); });
}

RequestListener::~RequestListener() {
    impl_->stop[1] = Descriptor(); // 閉じると、待っている方が起きる
    if (impl_->thread.joinable()) impl_->thread.join();
    ::unlink(impl_->path.c_str());
}

} // namespace velox::platform
