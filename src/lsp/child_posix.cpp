// Domain: lsp
#include "child.h"
#include "velox/base/wide.h"
#include "velox/lsp/client.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <vector>

namespace velox::lsp {

/// 入出力の両方に 1 本のソケットを使う。書く側で SIGPIPE を受けずに済む。
struct Child::Impl {
    pid_t process = -1;
    int socket = -1;
    std::atomic<bool> stopped = false;
};

Child::Child(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Child::~Child() {
    stop();
    ::close(impl_->socket);
    while (::waitpid(impl_->process, nullptr, 0) < 0 && errno == EINTR) {}
}

std::unique_ptr<Child> Child::start(std::span<const std::string> command,
                                    const std::filesystem::path& directory) {
    std::array<int, 2> ends{-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends.data()) != 0) return nullptr;
    std::vector<std::string> words(command.begin(), command.end());
    std::vector<char*> arguments;
    for (auto& word : words) arguments.push_back(word.data());
    arguments.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawnattr_init(&attributes);
    ::posix_spawn_file_actions_adddup2(&actions, ends[1], STDIN_FILENO);
    ::posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO);
    ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    ::posix_spawn_file_actions_addchdir_np(&actions, directory.c_str());
    // 止めるときに、サーバーが起こしたものも一緒に止められるよう、組を分ける。
    ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    ::posix_spawnattr_setpgroup(&attributes, 0);
    auto impl = std::make_unique<Impl>();
    const int failed = ::posix_spawn(&impl->process, arguments[0], &actions, &attributes,
                                     arguments.data(), environ);
    ::posix_spawnattr_destroy(&attributes);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(ends[1]);
    if (failed != 0) {
        ::close(ends[0]);
        return nullptr;
    }
    impl->socket = ends[0];
    return std::unique_ptr<Child>(new Child(std::move(impl)));
}

std::optional<std::size_t> Child::read(std::span<char> out) {
    ssize_t length = 0;
    do {
        length = ::recv(impl_->socket, out.data(), out.size(), 0);
    } while (length < 0 && errno == EINTR);
    if (length <= 0) return std::nullopt;
    return static_cast<std::size_t>(length);
}

bool Child::write(std::string_view bytes) {
    while (!bytes.empty()) {
        const ssize_t length = ::send(impl_->socket, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (length < 0 && errno == EINTR) continue;
        if (length <= 0) return false;
        bytes.remove_prefix(static_cast<std::size_t>(length));
    }
    return true;
}

void Child::stop() noexcept {
    if (impl_->stopped.exchange(true)) return;
    ::shutdown(impl_->socket, SHUT_RDWR);
    ::kill(-impl_->process, SIGKILL);
}

std::filesystem::path find_program(const std::string& name) {
    const auto runnable = [](const std::filesystem::path& path) {
        std::error_code error;
        return std::filesystem::is_regular_file(path, error) && ::access(path.c_str(), X_OK) == 0;
    };
    const auto wanted = base::path_from_utf8(name);
    if (wanted.is_absolute()) return runnable(wanted) ? wanted : std::filesystem::path();
    const auto places = base::environment_path("PATH");
    if (!places || wanted.has_parent_path()) return {};
    std::string_view rest = places->native();
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find(':'), rest.size());
        const std::filesystem::path folder(rest.substr(0, end));
        rest.remove_prefix(std::min(end + 1, rest.size()));
        if (folder.is_absolute() && runnable(folder / wanted)) return folder / wanted;
    }
    return {};
}

} // namespace velox::lsp
