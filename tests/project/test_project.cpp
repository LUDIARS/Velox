// Domain: project
#include "velox/base/wide.h"
#include "velox/project/grep.h"
#include "velox/project/ignore.h"

#include <lapilli/test/check.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>

using namespace velox;
using namespace velox::project;

namespace {

struct Folder {
    std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("velox-project-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    base::JobPool pool{3};
    Folder() { std::filesystem::create_directories(root / ".git" / "info"); }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    void write(const std::string& path, std::string_view bytes) const {
        std::filesystem::create_directories((root / base::path_from_utf8(path)).parent_path());
        std::ofstream(root / base::path_from_utf8(path), std::ios::binary) << bytes;
    }
    std::string read(const std::string& path) const {
        std::ifstream file(root / base::path_from_utf8(path), std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }
};

} // namespace

LAPILLI_TEST("glob は / の前後を区別して照合する") {
    LAPILLI_CHECK(glob_match("*.cpp", "a.cpp") && !glob_match("*.cpp", "a/b.cpp") &&
                  !glob_match("*.cpp", "a.cpp2"));
    LAPILLI_CHECK(glob_match("**/*.cpp", "a.cpp") && glob_match("**/*.cpp", "x/y/a.cpp"));
    LAPILLI_CHECK(glob_match("src/**", "src/a/b") && !glob_match("src/**", "srcs/a"));
    LAPILLI_CHECK(glob_match("a/**/z", "a/z") && glob_match("a/**/z", "a/b/c/z") &&
                  !glob_match("a/**/z", "a/bz"));
    LAPILLI_CHECK(glob_match("[a-c]?.[!x]", "bq.y") && !glob_match("[a-c]?.[!x]", "dq.y") &&
                  !glob_match("[a-c]?.[!x]", "bq.x"));
    LAPILLI_CHECK(glob_match("a*b*c", "aXbYbZc") && !glob_match("a*b*c", "aXbY") &&
                  glob_match("\\*", "*") && !glob_match("\\*", "a"));
    LAPILLI_CHECK(glob_match("x*", "x") && !glob_match("x", "") && glob_match("**", "a/b"));
}

LAPILLI_TEST(".gitignore は内側と後ろの決まりを優先し、無視したフォルダーには入らない") {
    Folder folder;
    folder.write(".git/info/exclude", "local.txt\n");
    folder.write(".git/config", "x");
    folder.write(".gitignore", "# comment\n*.log\nbuild/\n/top.txt\n!keep.log\ndocs/*.tmp\n");
    folder.write("a.cpp", "");
    folder.write("x.log", "");
    folder.write("keep.log", "");
    folder.write("local.txt", "");
    folder.write("top.txt", "");
    folder.write("sub/top.txt", "");
    folder.write("build/out.cpp", "");
    folder.write("sub/build/out.cpp", "");
    folder.write("docs/a.tmp", "");
    folder.write("docs/deep/a.tmp", "");
    folder.write("sub/.gitignore", "!*.log\nsecret\n");
    folder.write("sub/y.log", "");
    folder.write("sub/secret", "");
    folder.write("日本語/ファイル.txt", "");
    const auto files = list_files(folder.root, folder.pool, {});
    const std::vector<std::string> expected{
        ".gitignore",     "a.cpp",       "docs/deep/a.tmp", "keep.log",
        "sub/.gitignore", "sub/top.txt", "sub/y.log",       "日本語/ファイル.txt"};
    std::string listed, wanted;
    for (const auto& path : files.paths) listed += path + "\n";
    for (const auto& path : expected) wanted += path + "\n";
    LAPILLI_CHECK_EQ(listed, wanted);
    LAPILLI_CHECK(!files.truncated && !files.cancelled);
    LAPILLI_CHECK(find_root(folder.root / "sub" / "top.txt") == folder.root);
    LAPILLI_CHECK(list_files(folder.root, folder.pool, {}, 3).truncated);
}

LAPILLI_TEST("絞り込みは名前、フォルダー、除外を組み合わせられる") {
    LAPILLI_CHECK(included("", "a/b.cpp") && included("*.h,*.cpp", "a/b.cpp") &&
                  !included("*.h", "a/b.cpp"));
    LAPILLI_CHECK(included("src", "src/a.cpp") && !included("src", "srcs/a.cpp") &&
                  included("src/**/*.cpp", "src/x/a.cpp"));
    LAPILLI_CHECK(included("*.cpp !tests", "src/a.cpp") &&
                  !included("*.cpp !tests", "tests/a.cpp") && !included("!*.md", "x.md"));
}

LAPILLI_TEST("検索の結果を一覧にし、一覧で直した行だけを元のファイルに書き戻す") {
    Folder folder;
    folder.write("a.txt", "one\r\nfoo foo\r\nthree\r\nfoo");
    folder.write("b/sjis.txt", "\x95\x5C\x8E\xA6 foo\n"); // 表示 foo
    folder.write("binary", std::string_view("foo\0foo", 7));
    folder.write("open.txt", "nothing\n");
    folder.write("long.txt", "foo" + std::string(2000, 'x') + "\n");
    const auto files = list_files(folder.root, folder.pool, {});
    const auto pattern = search::Pattern::compile({.text = "foo"}).value();
    std::map<std::string, FileHits> found;
    const auto summary =
        grep(files, pattern, {}, {{"open.txt", text::Text::from_string("x\nfoo\n")}}, folder.pool,
             {}, [&](FileHits hits) { found.emplace(hits.path, hits); });
    LAPILLI_CHECK(summary.files == 4 && summary.lines == 5 && !summary.truncated &&
                  !found.contains("binary"));
    LAPILLI_CHECK(found["a.txt"].hits.size() == 2 && found["a.txt"].hits[0].matches.size() == 2 &&
                  found["a.txt"].hits[1].line == 4);
    LAPILLI_CHECK(found["b/sjis.txt"].hits[0].text == "表示 foo" &&
                  found["open.txt"].hits[0].line == 2 && found["long.txt"].hits[0].shortened);

    std::string listing = "# 検索: foo\n\n";
    for (const auto& [path, hits] : found) listing += format_hits(hits);
    const auto original = parse_results(listing);
    LAPILLI_CHECK_EQ(original.size(), std::size_t{4}); // 途中までの行は入らない
    const auto text = text::Text::from_string(listing);
    const auto place = location_at(text, listing.find("4: foo"));
    LAPILLI_CHECK(place && place->path == "a.txt" && place->line == 4);
    LAPILLI_CHECK(location_at(text, listing.find("b/sjis"))->line == 0 && !location_at(text, 0));

    const auto change = [&](std::string_view from, std::string_view to) {
        listing.replace(listing.find(from), from.size(), to);
    };
    change("2: foo foo", "2: bar foo");
    change("表示 foo", "表");
    change("4: foo", "4: ");
    folder.write("b/other.txt", "");
    folder.write("a.txt", "one\r\nfoo foo\r\nthree\r\nFOO"); // 4 行目だけ、検索の後に変わった
    const auto applied = apply_edits(folder.root, original, parse_results(listing));
    LAPILLI_CHECK(applied.lines == 2 && applied.files == 2 && applied.conflicts.size() == 1);
    LAPILLI_CHECK_EQ(folder.read("a.txt"), std::string("one\r\nbar foo\r\nthree\r\nFOO"));
    LAPILLI_CHECK_EQ(folder.read("b/sjis.txt"), std::string("\x95\x5C\n"));
}

LAPILLI_TEST("上限と打ち切りを守る") {
    Folder folder;
    for (int i = 0; i < 40; ++i) folder.write("f" + std::to_string(i), "a\na\na\n");
    const auto files = list_files(folder.root, folder.pool, {});
    const auto pattern = search::Pattern::compile({.text = "a"}).value();
    std::size_t lines = 0;
    const auto summary = grep(files, pattern, {.include = {}, .limit = 10}, {}, folder.pool, {},
                              [&](const FileHits& hits) { lines += hits.hits.size(); });
    LAPILLI_CHECK(summary.truncated && summary.lines == 10 && lines == 10);
    base::CancelFlag cancel;
    cancel.cancel();
    LAPILLI_CHECK(grep(files, pattern, {}, {}, folder.pool, cancel, [](const FileHits&) {}).lines ==
                  0);
}
