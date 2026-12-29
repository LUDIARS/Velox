// Domain: text-buffer
#include "velox/text/mapped_file.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <string>

namespace velox::text {
namespace {

FileError from_last_error(FileError fallback) noexcept {
    switch (::GetLastError()) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND: return FileError::NotFound;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION: return FileError::AccessDenied;
        default: return fallback;
    }
}

HANDLE as_handle(std::intptr_t value) noexcept { return std::bit_cast<HANDLE>(value); }

/// 読み終わりを待つためのもの。スレッドごとに 1 つ持つ。
class Event {
public:
    Event() : handle_(::CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~Event() {
        if (handle_ != nullptr) ::CloseHandle(handle_);
    }
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
    [[nodiscard]] HANDLE get() const noexcept { return handle_; }

private:
    HANDLE handle_;
};

} // namespace

std::expected<MappedFile, FileError> MappedFile::open(const std::filesystem::path& path) {
    // 同期のハンドルは、読み込みを 1 つずつ順番に行う。並列に読めるように、重複 I/O で開く。
    HANDLE file = ::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const FileError error = from_last_error(FileError::MapFailed);
        const DWORD attributes = ::GetFileAttributesW(path.c_str());
        const bool folder =
            attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        return std::unexpected(folder ? FileError::NotRegularFile : error);
    }
    LARGE_INTEGER size{};
    if (::GetFileType(file) != FILE_TYPE_DISK || !::GetFileSizeEx(file, &size)) {
        ::CloseHandle(file);
        return std::unexpected(FileError::NotRegularFile);
    }
    MappedFile mapped;
    if (size.QuadPart > 0) {
        HANDLE section = ::CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        const void* at =
            section != nullptr ? ::MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0) : nullptr;
        if (section != nullptr) ::CloseHandle(section);
        if (at == nullptr) {
            ::CloseHandle(file);
            return std::unexpected(FileError::MapFailed);
        }
        mapped.data_ = static_cast<const char*>(at);
        mapped.size_ = static_cast<std::size_t>(size.QuadPart);
    }
    mapped.file_ = std::bit_cast<std::intptr_t>(file);
    return mapped;
}

MappedFile::~MappedFile() {
    if (data_ != nullptr) ::UnmapViewOfFile(data_);
    if (file_ != -1) ::CloseHandle(as_handle(file_));
}

std::expected<std::string, FileError> read_file(const std::filesystem::path& path,
                                                std::size_t limit) {
    HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return std::unexpected(from_last_error(FileError::NotRegularFile));
    LARGE_INTEGER size{};
    const bool regular =
        ::GetFileType(file) == FILE_TYPE_DISK && ::GetFileSizeEx(file, &size) != FALSE;
    if (!regular || static_cast<std::uint64_t>(size.QuadPart) > limit) {
        ::CloseHandle(file);
        return std::unexpected(regular ? FileError::TooLarge : FileError::NotRegularFile);
    }
    std::string out;
    out.resize_and_overwrite(
        static_cast<std::size_t>(size.QuadPart), [&](char* at, std::size_t count) {
            std::size_t done = 0;
            while (done < count) {
                constexpr std::size_t kMost = std::size_t{1} << 30;
                const auto wanted = static_cast<DWORD>(std::min(kMost, count - done));
                DWORD got = 0;
                if (!::ReadFile(file, at + done, wanted, &got, nullptr) || got == 0) break;
                done += got;
            }
            return done;
        });
    ::CloseHandle(file);
    return out;
}

std::string_view MappedFile::read(std::size_t offset, std::size_t length,
                                  std::span<char> buffer) const noexcept {
    const auto mapped = bytes().substr(offset, length);
    if (file_ == -1 || mapped.size() > buffer.size()) return mapped;
    thread_local const Event finished;
    if (finished.get() == nullptr) return mapped;
    OVERLAPPED at{};
    at.Offset = static_cast<DWORD>(offset & 0xFFFFFFFF);
    at.OffsetHigh = static_cast<DWORD>(static_cast<std::uint64_t>(offset) >> 32);
    at.hEvent = finished.get();
    DWORD got = 0;
    const HANDLE file = as_handle(file_);
    bool done = ::ReadFile(file, buffer.data(), static_cast<DWORD>(mapped.size()), &got, &at) != 0;
    // メモリーに無い所は後から届く。buffer を使い終わるまで、必ず待つ。
    if (!done && ::GetLastError() == ERROR_IO_PENDING)
        done = ::GetOverlappedResult(file, &at, &got, TRUE) != 0;
    return done && got == mapped.size() ? std::string_view(buffer.data(), got) : mapped;
}

void MappedFile::prefetch() const noexcept {
    if (data_ == nullptr) return;
    WIN32_MEMORY_RANGE_ENTRY range{const_cast<char*>(data_), size_};
    ::PrefetchVirtualMemory(::GetCurrentProcess(), 1, &range, 0);
}

std::expected<AtomicFile, FileError> AtomicFile::create(const std::filesystem::path& path) {
    static std::atomic<unsigned> serial =
        0; // VELOX_ALLOW_GLOBAL: 同じプロセスの中で一時ファイルの名前を重ねないための通し番号
    AtomicFile file;
    std::error_code ignored;
    const auto resolved = std::filesystem::weakly_canonical(path, ignored);
    file.target_ = ignored ? path : resolved;
    file.temporary_ = file.target_;
    file.temporary_ += L".velox-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
                       std::to_wstring(serial.fetch_add(1));
    HANDLE handle = ::CreateFileW(file.temporary_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return std::unexpected(from_last_error(FileError::WriteFailed));
    file.handle_ = std::bit_cast<std::intptr_t>(handle);
    return file;
}

AtomicFile::~AtomicFile() {
    if (handle_ == -1) return;
    ::CloseHandle(as_handle(handle_));
    ::DeleteFileW(temporary_.c_str());
}

std::expected<void, FileError> AtomicFile::write(std::string_view bytes) {
    constexpr std::size_t kStep = std::size_t{64} << 20;
    while (!bytes.empty()) {
        const auto wanted = static_cast<DWORD>(std::min(bytes.size(), kStep));
        DWORD written = 0;
        if (!::WriteFile(as_handle(handle_), bytes.data(), wanted, &written, nullptr) ||
            written == 0) {
            return std::unexpected(FileError::WriteFailed);
        }
        bytes.remove_prefix(written);
    }
    return {};
}

std::expected<void, FileError> AtomicFile::commit() {
    const bool flushed = ::FlushFileBuffers(as_handle(handle_)) != 0;
    ::CloseHandle(as_handle(handle_));
    handle_ = -1;
    if (!flushed) {
        ::DeleteFileW(temporary_.c_str());
        return std::unexpected(FileError::WriteFailed);
    }
    // ReplaceFileW は元のファイルの属性と権限を引き継ぐ。元が無いときは改名で済ませる。
    if (::ReplaceFileW(target_.c_str(), temporary_.c_str(), nullptr,
                       REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
        return {};
    if (::GetLastError() == ERROR_FILE_NOT_FOUND &&
        ::MoveFileExW(temporary_.c_str(), target_.c_str(), MOVEFILE_WRITE_THROUGH)) {
        return {};
    }
    // 古い Windows は、マップ中のファイルを消せない。元のファイルを改名して残してから置き換える。
    if (::GetLastError() == ERROR_USER_MAPPED_FILE ||
        ::GetLastError() == ERROR_UNABLE_TO_REMOVE_REPLACED) {
        const auto backup = std::filesystem::path(temporary_.wstring() + L".old");
        if (::ReplaceFileW(target_.c_str(), temporary_.c_str(), backup.c_str(),
                           REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) {
            ::DeleteFileW(backup.c_str());
            return {};
        }
    }
    const FileError error = from_last_error(FileError::WriteFailed);
    ::DeleteFileW(temporary_.c_str());
    return std::unexpected(error);
}

} // namespace velox::text
