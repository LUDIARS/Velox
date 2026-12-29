// Domain: text-buffer
#include "velox/text/mapped_file.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <string>

namespace velox::text {
namespace {

FileError from_errno(int code, FileError fallback) noexcept {
    if (code == ENOENT || code == ENOTDIR) return FileError::NotFound;
    if (code == EACCES || code == EPERM || code == EROFS) return FileError::AccessDenied;
    return fallback;
}

} // namespace

std::expected<MappedFile, FileError> MappedFile::open(const std::filesystem::path& path) {
    // O_NONBLOCK: 名前付きパイプを渡されても、開くところで止まらないようにする。
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (file < 0) return std::unexpected(from_errno(errno, FileError::MapFailed));
    struct stat info{};
    if (::fstat(file, &info) != 0 || !S_ISREG(info.st_mode)) {
        ::close(file);
        return std::unexpected(FileError::NotRegularFile);
    }
    if (info.st_size < 0 || info.st_size > PTRDIFF_MAX) {
        ::close(file);
        return std::unexpected(FileError::TooLarge);
    }
    MappedFile mapped;
    const auto size = static_cast<std::size_t>(info.st_size);
    if (size > 0) {
        void* const at = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0);
        if (at == MAP_FAILED) {
            ::close(file);
            return std::unexpected(FileError::MapFailed);
        }
        mapped.data_ = static_cast<const char*>(at);
        mapped.size_ = size;
    }
    ::close(file);
    return mapped;
}

MappedFile::~MappedFile() {
    if (data_ != nullptr) ::munmap(const_cast<char*>(data_), size_);
}

void MappedFile::prefetch() const noexcept {
    if (data_ != nullptr) ::madvise(const_cast<char*>(data_), size_, MADV_WILLNEED);
}

std::expected<std::string, FileError> read_file(const std::filesystem::path& path,
                                                std::size_t limit) {
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (file < 0) return std::unexpected(from_errno(errno, FileError::NotRegularFile));
    struct stat info{};
    const bool regular = ::fstat(file, &info) == 0 && S_ISREG(info.st_mode);
    if (!regular || static_cast<std::uint64_t>(info.st_size) > limit) {
        ::close(file);
        return std::unexpected(regular ? FileError::TooLarge : FileError::NotRegularFile);
    }
    std::string out;
    out.resize_and_overwrite(static_cast<std::size_t>(info.st_size),
                             [&](char* at, std::size_t count) {
                                 std::size_t done = 0;
                                 while (done < count) {
                                     const ssize_t got = ::read(file, at + done, count - done);
                                     if (got <= 0) break;
                                     done += static_cast<std::size_t>(got);
                                 }
                                 return done;
                             });
    ::close(file);
    return out;
}

std::string_view MappedFile::read(std::size_t offset, std::size_t length,
                                  std::span<char> /*buffer*/) const noexcept {
    return bytes().substr(offset, length);
}

std::expected<AtomicFile, FileError> AtomicFile::create(const std::filesystem::path& path) {
    AtomicFile file;
    std::error_code ignored;
    // 記号リンクは、リンクではなくリンク先を置き換える。
    const auto resolved = std::filesystem::weakly_canonical(path, ignored);
    file.target_ = ignored ? path : resolved;
    std::string name = file.target_.string() + ".velox-XXXXXX";
    const int handle = ::mkstemp(name.data());
    if (handle < 0) return std::unexpected(from_errno(errno, FileError::WriteFailed));
    file.temporary_ = name;
    file.handle_ = handle;
    struct stat info{};
    const mode_t mode = ::stat(file.target_.c_str(), &info) == 0 ? info.st_mode & 07777 : 0644;
    if (::fchmod(handle, mode) != 0) return std::unexpected(FileError::WriteFailed);
    return file;
}

AtomicFile::~AtomicFile() {
    if (handle_ < 0) return;
    ::close(static_cast<int>(handle_));
    ::unlink(temporary_.c_str());
}

std::expected<void, FileError> AtomicFile::write(std::string_view bytes) {
    while (!bytes.empty()) {
        const auto written = ::write(static_cast<int>(handle_), bytes.data(), bytes.size());
        if (written < 0) {
            if (errno == EINTR) continue;
            return std::unexpected(FileError::WriteFailed);
        }
        bytes.remove_prefix(static_cast<std::size_t>(written));
    }
    return {};
}

std::expected<void, FileError> AtomicFile::commit() {
    if (::fsync(static_cast<int>(handle_)) != 0) return std::unexpected(FileError::WriteFailed);
    if (::rename(temporary_.c_str(), target_.c_str()) != 0)
        return std::unexpected(from_errno(errno, FileError::WriteFailed));
    ::close(static_cast<int>(handle_));
    handle_ = -1;
    return {};
}

} // namespace velox::text
