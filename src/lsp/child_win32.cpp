// Domain: lsp
#include "child.h"
#include "velox/base/wide.h"
#include "velox/lsp/client.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <vector>

namespace velox::lsp {
namespace {

struct CloseHandle {
    using pointer = HANDLE;
    void operator()(HANDLE handle) const noexcept { ::CloseHandle(handle); }
};
using Handle = std::unique_ptr<HANDLE, CloseHandle>;

/// 決まった規則 (CommandLineToArgvW が読める形) で、語を 1 本の文字列にする。
void append_quoted(std::wstring& out, const std::wstring& word) {
    if (!out.empty()) out += L' ';
    out += L'"';
    std::size_t slashes = 0;
    for (const wchar_t c : word) {
        if (c == L'"') out.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        out += c;
    }
    out.append(slashes, L'\\');
    out += L'"';
}

/// 子に渡す側だけを引き継げるようにした、1 方向のパイプ。
struct Pipe {
    Handle read, write;
};
std::optional<Pipe> make_pipe(bool child_reads) {
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    if (::CreatePipe(&read, &write, &security, 1U << 16U) == 0) return std::nullopt;
    Pipe pipe{Handle(read), Handle(write)};
    ::SetHandleInformation(child_reads ? write : read, HANDLE_FLAG_INHERIT, 0);
    return pipe;
}

/// 引き継ぐハンドルを 3 本だけに絞る。ほかのスレッドが開いているものは渡さない。
class Inherited {
public:
    explicit Inherited(std::array<HANDLE, 3> handles) : handles_(handles) {
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        storage_.resize(size);
        void* const memory = storage_.data();
        auto* const list = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory);
        if (::InitializeProcThreadAttributeList(list, 1, 0, &size) == 0) return;
        list_ = list;
        good_ =
            ::UpdateProcThreadAttribute(list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                        handles_.data(), sizeof(handles_), nullptr, nullptr) != 0;
    }
    ~Inherited() {
        if (list_ != nullptr) ::DeleteProcThreadAttributeList(list_);
    }
    Inherited(const Inherited&) = delete;
    Inherited& operator=(const Inherited&) = delete;
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() const noexcept {
        return good_ ? list_ : nullptr;
    }

private:
    std::array<HANDLE, 3> handles_;
    std::vector<std::byte> storage_;
    LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
    bool good_ = false;
};

} // namespace

struct Child::Impl {
    Handle job, process, input, output;
    std::atomic<bool> stopped = false;
};

Child::Child(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Child::~Child() { stop(); }

std::unique_ptr<Child> Child::start(std::span<const std::string> command,
                                    const std::filesystem::path& directory) {
    auto input = make_pipe(true);
    auto output = make_pipe(false);
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    const HANDLE opened = ::CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        &security, OPEN_EXISTING, 0, nullptr);
    if (opened == INVALID_HANDLE_VALUE) return nullptr;
    const Handle nowhere(opened);
    // 仕事の箱に入れ、閉じたときや Velox が落ちたときに、サーバーも必ず終わるようにする。
    Handle job(::CreateJobObjectW(nullptr, nullptr));
    if (!input || !output || !job) return nullptr;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    ::SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits,
                              sizeof(limits));

    const Inherited inherited({input->read.get(), output->write.get(), nowhere.get()});
    if (inherited.get() == nullptr) return nullptr;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input->read.get();
    startup.StartupInfo.hStdOutput = output->write.get();
    startup.StartupInfo.hStdError = nowhere.get();
    startup.lpAttributeList = inherited.get();
    std::wstring line;
    for (const auto& word : command) append_quoted(line, base::widen(word));
    PROCESS_INFORMATION process{};
    if (::CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE,
                         CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                         nullptr, directory.c_str(), &startup.StartupInfo, &process) == 0)
        return nullptr;
    const Handle thread(process.hThread);
    auto impl = std::make_unique<Impl>();
    impl->process.reset(process.hProcess);
    if (::AssignProcessToJobObject(job.get(), process.hProcess) == 0) {
        ::TerminateProcess(process.hProcess, 1);
        return nullptr;
    }
    ::ResumeThread(thread.get());
    impl->job = std::move(job);
    impl->input = std::move(input->write);
    impl->output = std::move(output->read);
    return std::unique_ptr<Child>(new Child(std::move(impl)));
}

std::optional<std::size_t> Child::read(std::span<char> out) {
    DWORD length = 0;
    if (::ReadFile(impl_->output.get(), out.data(), static_cast<DWORD>(out.size()), &length,
                   nullptr) == 0 ||
        length == 0)
        return std::nullopt;
    return length;
}

bool Child::write(std::string_view bytes) {
    constexpr std::size_t kPart = std::size_t{1} << 20;
    while (!bytes.empty()) {
        const auto part = static_cast<DWORD>(std::min(bytes.size(), kPart));
        DWORD length = 0;
        if (::WriteFile(impl_->input.get(), bytes.data(), part, &length, nullptr) == 0)
            return false;
        bytes.remove_prefix(length);
    }
    return true;
}

void Child::stop() noexcept {
    // 相手が終わればパイプも切れ、待っている read と write が戻る。
    if (!impl_->stopped.exchange(true)) ::TerminateJobObject(impl_->job.get(), 0);
}

std::filesystem::path find_program(const std::string& name) {
    const auto wanted = base::path_from_utf8(name);
    std::error_code error;
    if (wanted.is_absolute())
        return std::filesystem::is_regular_file(wanted, error) ? wanted : std::filesystem::path();
    const auto places = base::environment_path("PATH");
    if (!places || wanted.has_parent_path()) return {};
    std::wstring_view rest = places->native();
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find(L';'), rest.size());
        const std::filesystem::path folder(rest.substr(0, end));
        rest.remove_prefix(std::min(end + 1, rest.size()));
        if (!folder.is_absolute()) continue;
        for (const wchar_t* const ending : {L"", L".exe", L".cmd"}) {
            auto found = folder / wanted;
            found += ending;
            if ((*ending != L'\0' || wanted.has_extension()) &&
                std::filesystem::is_regular_file(found, error))
                return found;
        }
    }
    return {};
}

} // namespace velox::lsp
