// Domain: text-buffer
#include "velox/text/mapped_file.h"

#include <lapilli/test/check.hpp>

#include <filesystem>

using namespace velox::text;

LAPILLI_TEST("日本語の名前のファイルを、マップしたまま置き換えて保存できる") {
    const auto folder =
        std::filesystem::temp_directory_path() / std::filesystem::path(u8"velox 試験");
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const auto path = folder / std::filesystem::path(u8"保存 先.txt");
    LAPILLI_CHECK(write_file(path, "old content").has_value());
    const auto before = MappedFile::open(path);
    LAPILLI_CHECK(before && before->bytes() == "old content");
    LAPILLI_CHECK(write_file(path, "new").has_value());
    LAPILLI_CHECK(before->bytes() == "old content");
    const auto after = MappedFile::open(path);
    LAPILLI_CHECK(after && after->bytes() == "new");
    {
        auto abandoned = AtomicFile::create(path);
        LAPILLI_CHECK(abandoned && abandoned->write("half").has_value());
    }
    LAPILLI_CHECK(MappedFile::open(path)->bytes() == "new");
    std::size_t files = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(folder)) ++files;
    LAPILLI_CHECK_EQ(files, std::size_t{1});
    LAPILLI_CHECK(write_file(path, "").has_value());
    LAPILLI_CHECK(MappedFile::open(path)->bytes().empty());
    LAPILLI_CHECK(MappedFile::open(folder).error() == FileError::NotRegularFile);
    LAPILLI_CHECK(MappedFile::open(folder / "none").error() == FileError::NotFound);
}
