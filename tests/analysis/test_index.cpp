// Domain: analysis
#include "velox/analysis/index.h"
#include "velox/analysis/overview.h"

#include <lapilli/test/check.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace velox;

namespace {

struct Folder {
    std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("velox-analysis-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    base::JobPool pool{3};
    base::CancelFlag cancel;

    Folder() { std::filesystem::create_directories(root); }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    void write(const std::string& path, const std::string& text) const {
        std::filesystem::create_directories((root / path).parent_path());
        std::ofstream(root / path, std::ios::binary) << text;
    }
    [[nodiscard]] project::FileList list() { return project::list_files(root, pool, cancel); }
    [[nodiscard]] analysis::IndexPtr build(const analysis::IndexPtr& before = {}) {
        return analysis::build(
            list(), before,
            [](std::string_view path) {
                return path.ends_with(".cpp") || path.ends_with(".h") ? syntax::Grammar::find("C++")
                                                                      : nullptr;
            },
            pool, cancel);
    }
};

std::string place(const analysis::Place& item) {
    return item.file->path + ":" + std::to_string(item.get().line + 1) + " " +
           std::string(item.scope()) + "::" + std::string(item.name());
}

void fill(const Folder& folder) {
    folder.write("CMakeLists.txt", "project(x)\n");
    folder.write("include/lib/reader.h",
                 "namespace lib {\nclass Reader {\n    int next();\n};\n}\n");
    folder.write(
        "src/reader.cpp",
        "#include \"lib/reader.h\"\n#include <vector>\nint lib::Reader::next() { return 1; }\n");
    folder.write("src/image.bin", std::string("\0\1\2", 3));
    folder.write("src/broken.cpp", std::string("\0\1\2", 3));
}

} // namespace

LAPILLI_TEST("定義を探せて、中身のある定義が先に来る") {
    Folder folder;
    fill(folder);
    const auto index = folder.build();
    LAPILLI_CHECK_EQ(index->files.size(), std::size_t{3});
    const auto found = analysis::find(*index, "next");
    LAPILLI_CHECK_EQ(found.size(), std::size_t{2});
    LAPILLI_CHECK_EQ(place(found[0]), std::string("src/reader.cpp:3 lib::Reader::next"));
    LAPILLI_CHECK_EQ(place(found[1]), std::string("include/lib/reader.h:3 lib::Reader::next"));
    const auto near = analysis::search(*index, "read", 10, folder.pool);
    LAPILLI_CHECK_EQ(place(near.front()), std::string("include/lib/reader.h:2 lib::Reader"));
    LAPILLI_CHECK_EQ(analysis::search(*index, "Reader::ne", 1, folder.pool).size(), std::size_t{1});
    LAPILLI_CHECK(analysis::search(*index, "Writer::ne", 1, folder.pool).empty());
}

LAPILLI_TEST("変わったファイルだけを作り直し、ディスクに残した索引から続けられる") {
    Folder folder;
    fill(folder);
    const auto first = folder.build();
    LAPILLI_CHECK(folder.build(first) == first);
    const auto cache = folder.root / ".cache";
    LAPILLI_CHECK(analysis::save(*first, cache, folder.pool).has_value());
    const auto loaded = analysis::load(cache, folder.pool);
    LAPILLI_CHECK_EQ(loaded->files.size(), first->files.size());
    for (std::size_t i = 0; i < first->files.size(); ++i) {
        LAPILLI_CHECK_EQ(loaded->files[i]->path, first->files[i]->path);
        LAPILLI_CHECK(loaded->files[i]->stamp == first->files[i]->stamp);
        LAPILLI_CHECK(loaded->files[i]->outline == first->files[i]->outline);
    }
    std::filesystem::remove(folder.root / "include/lib/reader.h");
    folder.write("src/reader.cpp", "int renamed_function() { return 1; }\n");
    const auto second = folder.build(loaded);
    LAPILLI_CHECK_EQ(second->files.size(), std::size_t{2});
    LAPILLI_CHECK(analysis::find(*second, "next").empty());
    LAPILLI_CHECK_EQ(analysis::find(*second, "renamed_function").size(), std::size_t{1});
    // 変わっていないファイルは、同じものを使い回す。
    LAPILLI_CHECK(second->find("src/broken.cpp") == loaded->find("src/broken.cpp"));
}

LAPILLI_TEST("壊れた索引は捨てて、読める分だけ使う") {
    Folder folder;
    folder.write("cache/part-00.jsonl", "{こわれている\n");
    folder.write(
        "cache/part-01.jsonl",
        "{\"source\":\"velox-symbols/0\",\"sourceId\":\"a\",\"fetchedAt\":\"\",\"raw\":{}}\n");
    LAPILLI_CHECK(analysis::load(folder.root / "cache", folder.pool)->files.empty());
    LAPILLI_CHECK(analysis::load(folder.root / "無い", folder.pool)->files.empty());
}

LAPILLI_TEST("構成と、フォルダーの間の依存をまとめる") {
    Folder folder;
    fill(folder);
    folder.write("web/package.json", "{}");
    const auto summary = analysis::overview(folder.list(), *folder.build());
    LAPILLI_CHECK_EQ(summary.builds.size(), std::size_t{2});
    LAPILLI_CHECK_EQ(summary.builds[0].name, std::string("CMake"));
    LAPILLI_CHECK_EQ(summary.builds[1].file, std::string("web/package.json"));
    const auto src = std::ranges::find(summary.folders, "src", &analysis::Folder::path);
    LAPILLI_CHECK(src != summary.folders.end());
    LAPILLI_CHECK_EQ(src->uses.front().first, std::string("include/lib"));
    LAPILLI_CHECK_EQ(*analysis::resolve_include(folder.list(), "lib/reader.h", "src/reader.cpp"),
                     std::string("include/lib/reader.h"));
    LAPILLI_CHECK(!analysis::resolve_include(folder.list(), "vector", "src/reader.cpp"));
    LAPILLI_CHECK(to_markdown(summary, "x", 10).contains("使う先: include/lib"));
}
