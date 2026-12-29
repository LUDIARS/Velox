// Domain: text-buffer
#include "velox/text/mapped_file.h"

#include <utility>

namespace velox::text {

std::string_view to_string(FileError error) noexcept {
    switch (error) {
        case FileError::NotFound: return "ファイルが見つかりません";
        case FileError::AccessDenied: return "ファイルを開く権限がありません";
        case FileError::NotRegularFile: return "通常のファイルではありません";
        case FileError::TooLarge: return "ファイルが大きすぎます";
        case FileError::MapFailed: return "ファイルを読み込めません";
        case FileError::WriteFailed: return "ファイルに書き込めません";
    }
    std::unreachable();
}

MappedFile::MappedFile(MappedFile&& other) noexcept
    : data_(std::exchange(other.data_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      file_(std::exchange(other.file_, -1)) {}

MappedFile& MappedFile::operator=(MappedFile&& other) noexcept {
    std::swap(data_, other.data_);
    std::swap(size_, other.size_);
    std::swap(file_, other.file_);
    return *this;
}

AtomicFile::AtomicFile(AtomicFile&& other) noexcept
    : target_(std::move(other.target_)),
      temporary_(std::move(other.temporary_)),
      handle_(std::exchange(other.handle_, -1)) {}

std::expected<void, FileError> write_file(const std::filesystem::path& path,
                                          std::string_view bytes) {
    auto file = AtomicFile::create(path);
    if (!file) return std::unexpected(file.error());
    if (auto written = file->write(bytes); !written) return written;
    return file->commit();
}

} // namespace velox::text
