// Domain: platform
// 名前付きパイプでの受け渡し。名前にログオンのセッションを入れ、ほかの利用者とは分ける。
#include "open_request.h"

#include <windows.h>

#include <array>
#include <span>
#include <thread>
#include <utility>

namespace velox::platform {
namespace {

constexpr DWORD kPatience = 5000; // 相手の返事を待つ時間 (ミリ秒)
constexpr DWORD kBuffer = 64 * 1024;

std::wstring pipe_name() {
    DWORD session = 0;
    ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
    std::array<wchar_t, 257> user{};
    auto length = static_cast<DWORD>(user.size());
    if (::GetUserNameW(user.data(), &length) == 0) user[0] = L'\0';
    std::wstring name = L"\\\\.\\pipe\\velox-" + std::to_wstring(session) + L"-";
    for (const wchar_t c : std::wstring_view(user.data())) name += c == L'\\' ? L'_' : c;
    return name;
}

struct CloseHandle {
    using pointer = HANDLE;
    void operator()(HANDLE handle) const noexcept {
        if (handle != INVALID_HANDLE_VALUE) ::CloseHandle(handle);
    }
};
using Handle = std::unique_ptr<HANDLE, CloseHandle>;

/// 重複 I/O の 1 回分。stop が立つか、時間が過ぎたら取り消す。
class Transfer {
public:
    explicit Transfer(HANDLE stop)
        : stop_(stop), done_(::CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

    [[nodiscard]] bool connect(HANDLE pipe) {
        begin();
        if (::ConnectNamedPipe(pipe, &state_) != 0) return true;
        if (::GetLastError() == ERROR_PIPE_CONNECTED) return true;
        return ::GetLastError() == ERROR_IO_PENDING && finish(pipe, INFINITE).has_value();
    }
    /// 読めた長さ。
    [[nodiscard]] std::optional<DWORD> read(HANDLE pipe, std::span<char> out) {
        begin();
        if (::ReadFile(pipe, out.data(), static_cast<DWORD>(out.size()), nullptr, &state_) == 0 &&
            ::GetLastError() != ERROR_IO_PENDING)
            return std::nullopt;
        return finish(pipe, kPatience);
    }
    [[nodiscard]] bool write(HANDLE pipe, std::string_view bytes) {
        begin();
        if (::WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), nullptr, &state_) ==
                0 &&
            ::GetLastError() != ERROR_IO_PENDING)
            return false;
        return finish(pipe, kPatience) == static_cast<DWORD>(bytes.size());
    }

private:
    void begin() {
        state_ = {};
        ::ResetEvent(done_.get());
        state_.hEvent = done_.get();
    }
    std::optional<DWORD> finish(HANDLE pipe, DWORD patience) {
        const std::array<HANDLE, 2> events{done_.get(), stop_};
        const DWORD count = stop_ == nullptr ? 1 : 2;
        const DWORD woken = ::WaitForMultipleObjects(count, events.data(), FALSE, patience);
        if (woken != WAIT_OBJECT_0) ::CancelIoEx(pipe, &state_);
        // 取り消したあとも、OS が state_ を使い終わるまで待つ。
        DWORD moved = 0;
        const BOOL ok = ::GetOverlappedResult(pipe, &state_, &moved, TRUE);
        return ok != 0 && woken == WAIT_OBJECT_0 ? std::optional(moved) : std::nullopt;
    }

    HANDLE stop_;
    Handle done_;
    OVERLAPPED state_{};
};

/// 終わりの印まで読む。
std::string receive(HANDLE pipe, Transfer& transfer) {
    std::string message;
    std::vector<char> buffer(kBuffer);
    while (!message.ends_with("\n\n") && message.size() < kLongestRequest) {
        const auto got = transfer.read(pipe, buffer);
        if (!got || *got == 0) return {};
        message.append(buffer.data(), *got);
    }
    return message;
}

} // namespace

bool hand_over(const OpenRequest& request) {
    if (!sendable(request)) return false;
    const std::wstring name = pipe_name();
    Handle pipe;
    // エクスプローラーでいくつも選んで開くと、いくつもの Velox が同時に来るので、順番を待つ。
    for (int attempt = 0; attempt < 20; ++attempt) {
        pipe.reset(::CreateFileW(
            name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        if (pipe.get() != INVALID_HANDLE_VALUE || ::GetLastError() != ERROR_PIPE_BUSY) break;
        ::WaitNamedPipeW(name.c_str(), kPatience);
    }
    if (pipe.get() == INVALID_HANDLE_VALUE) return false;
    // 起動されたばかりのこちらが持つ「前に出る権利」を、相手に譲る。
    ULONG server = 0;
    if (::GetNamedPipeServerProcessId(pipe.get(), &server) != 0) ::AllowSetForegroundWindow(server);
    Transfer transfer(nullptr);
    if (!transfer.write(pipe.get(), to_message(request))) return false;
    std::array<char, kAccepted.size()> answer{};
    const auto got = transfer.read(pipe.get(), answer);
    return got && std::string_view(answer.data(), *got) == kAccepted;
} // ここで切ると、相手が次を受けられるようになる

struct RequestListener::Impl {
    std::function<void(OpenRequest)> received;
    Handle stop{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::thread thread;

    Handle pipe;

    void run() const {
        Transfer transfer(stop.get());
        while (::WaitForSingleObject(stop.get(), 0) != WAIT_OBJECT_0) {
            if (transfer.connect(pipe.get())) {
                if (auto request = parse_message(receive(pipe.get(), transfer))) {
                    // 相手が返事を読むまで待ってから切る。
                    std::array<char, 1> rest{};
                    if (transfer.write(pipe.get(), kAccepted))
                        static_cast<void>(transfer.read(pipe.get(), rest));
                    received(std::move(*request));
                }
            }
            ::DisconnectNamedPipe(pipe.get());
        }
    }
};

RequestListener::RequestListener(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

std::unique_ptr<RequestListener> RequestListener::claim() {
    auto impl = std::make_unique<Impl>();
    // 最初の 1 つだけが受ける。ほかのコンピューターからは受けない。
    impl->pipe.reset(::CreateNamedPipeW(
        pipe_name().c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, kBuffer,
        kBuffer, 0, nullptr));
    if (impl->pipe.get() == INVALID_HANDLE_VALUE) return nullptr;
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): 非公開のコンストラクター (§C2.2)
    return std::unique_ptr<RequestListener>(new RequestListener(std::move(impl)));
}

void RequestListener::start(std::function<void(OpenRequest)> received) {
    impl_->received = std::move(received);
    impl_->thread = std::thread([impl = impl_.get()] { impl->run(); });
}

RequestListener::~RequestListener() {
    ::SetEvent(impl_->stop.get());
    if (impl_->thread.joinable()) impl_->thread.join();
}

} // namespace velox::platform
