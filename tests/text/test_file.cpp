// Domain: text-buffer
#include "velox/text/mapped_file.h"

#include <lapilli/test/check.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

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

LAPILLI_TEST("いくつものスレッドから、同時に別の所を読める") {
    const auto path = std::filesystem::temp_directory_path() / "velox-parallel-read.txt";
    std::string content;
    for (int i = 0; content.size() < 3'000'000; ++i) content += std::to_string(i) + "\n";
    LAPILLI_CHECK(write_file(path, content).has_value());
    {
        const auto file = MappedFile::open(path);
        LAPILLI_CHECK(file.has_value());
        std::vector<std::string> parts(8);
        std::vector<std::thread> threads;
        for (std::size_t each = 0; each < parts.size(); ++each)
            threads.emplace_back([&, each] {
                std::vector<char> buffer(10'000);
                const std::size_t length = content.size() / parts.size() + 1;
                const std::size_t end = std::min(content.size(), (each + 1) * length);
                for (std::size_t at = each * length; at < end; at += buffer.size())
                    parts[each] += file->read(at, std::min(buffer.size(), end - at), buffer);
            });
        for (auto& thread : threads) thread.join();
        std::string whole;
        for (const auto& part : parts) whole += part;
        LAPILLI_CHECK(whole == content);
    }
    std::filesystem::remove(path);
}
