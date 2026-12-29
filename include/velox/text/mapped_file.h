// Domain: text-buffer
// ファイルをコピーせずに読む。読み取り専用でメモリにマップする。
#pragma once
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace velox::text {

enum class FileError : std::uint8_t {
    NotFound,
    AccessDenied,
    NotRegularFile,
    TooLarge,
    MapFailed,
    WriteFailed
};
[[nodiscard]] std::string_view to_string(FileError error) noexcept;

/// マップしたファイル。ほかのプロセスの書き込み、削除、改名は妨げない。
class MappedFile {
public:
    [[nodiscard]] static std::expected<MappedFile, FileError> open(
        const std::filesystem::path& path);
    MappedFile() = default;
    ~MappedFile();
    MappedFile(MappedFile&& other) noexcept;
    MappedFile& operator=(MappedFile&& other) noexcept;
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    /// マップした中身。この MappedFile が生きている間だけ有効。
    [[nodiscard]] std::string_view bytes() const noexcept { return {data_, size_}; }
    /// これから全体を読むことを OS に伝える。待たない。
    void prefetch() const noexcept;
    /// 全体を順に読む処理のための読み取り。中身は bytes().substr(offset, length) と同じ。
    /// Windows では、マップしたページを割り当てる手間を避けるため buffer に写したものを返す。
    [[nodiscard]] std::string_view read(std::size_t offset, std::size_t length,
                                        std::span<char> buffer) const noexcept;

private:
    const char* data_ = nullptr; // 空のファイルでは null
    std::size_t size_ = 0;
    std::intptr_t file_ = -1; // Windows だけで使うファイルのハンドル
};

/// 同じフォルダーの一時ファイルに書き、ディスクへ流してから path に置き換える。
/// write は受け取った関数を何度でも呼んで中身を渡し、続けられないときは false を返す。
class AtomicFile {
public:
    [[nodiscard]] static std::expected<AtomicFile, FileError> create(
        const std::filesystem::path& path);
    ~AtomicFile();
    AtomicFile(AtomicFile&& other) noexcept;
    AtomicFile& operator=(AtomicFile&&) = delete;
    AtomicFile(const AtomicFile&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;

    [[nodiscard]] std::expected<void, FileError> write(std::string_view bytes);
    /// ここまで成功したときだけ path が新しい中身になる。
    [[nodiscard]] std::expected<void, FileError> commit();

private:
    AtomicFile() = default;
    std::filesystem::path target_;
    std::filesystem::path temporary_;
    std::intptr_t handle_ = -1;
};

/// 全体をメモリに読む。limit より大きければ TooLarge。小さなファイルを数多く読むのに使う。
[[nodiscard]] std::expected<std::string, FileError> read_file(const std::filesystem::path& path,
                                                              std::size_t limit = std::size_t(-1));

[[nodiscard]] std::expected<void, FileError> write_file(const std::filesystem::path& path,
                                                        std::string_view bytes);

} // namespace velox::text
