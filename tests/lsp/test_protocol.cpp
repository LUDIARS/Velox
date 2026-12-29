// Domain: tests
#include "velox/base/wide.h"
#include "velox/lsp/protocol.h"

#include <lapilli/test/check.hpp>

#include <string>

using namespace velox;
using lsp::Columns;

LAPILLI_TEST("届いたバイトを、切れ目に関わらず 1 通ずつに分ける") {
    const std::string stream = lsp::framed("{\"a\":1}") +
                               "content-length:  3 \r\nContent-Type: x\r\n\r\nあ" + lsp::framed("");
    for (std::size_t step = 1; step <= stream.size(); ++step) {
        lsp::Frames frames;
        std::string out;
        for (std::size_t at = 0; at < stream.size(); at += step) {
            frames.add(std::string_view(stream).substr(at, step));
            while (const auto body = frames.next()) out += *body + "|";
        }
        LAPILLI_CHECK_EQ(out, std::string("{\"a\":1}|あ||"));
        LAPILLI_CHECK(!frames.broken());
    }
}

LAPILLI_TEST("読めない見出しと長すぎる本文では、やり取りを打ち切る") {
    for (const std::string& bad :
         {std::string("Content-Length: -1\r\n\r\n"), std::string("Content-Length: 1x\r\n\r\n"),
          std::string("Hello: 1\r\n\r\n"), std::string("Content-Length: 99999999999999\r\n\r\n"),
          std::string("Content-Length: 99999999999999999999999\r\n\r\n"), std::string(5000, 'x')}) {
        lsp::Frames frames;
        frames.add(bad);
        LAPILLI_CHECK(!frames.next());
        LAPILLI_CHECK(frames.broken());
    }
}

LAPILLI_TEST("パスと URI を行き来できる") {
#ifdef _WIN32
    const auto path = base::path_from_utf8("C:\\作業 1\\a#b%.cpp");
    LAPILLI_CHECK_EQ(lsp::to_uri(path),
                     std::string("file:///C%3A/%E4%BD%9C%E6%A5%AD%201/a%23b%25.cpp"));
    LAPILLI_CHECK(lsp::from_uri("file:///c:/x/y.h") == base::path_from_utf8("c:/x/y.h"));
    LAPILLI_CHECK(lsp::from_uri(lsp::to_uri(L"\\\\server\\share\\a.h")) ==
                  std::filesystem::path(L"//server/share/a.h"));
#else
    const auto path = base::path_from_utf8("/作業 1/a#b%.cpp");
    LAPILLI_CHECK_EQ(lsp::to_uri(path), std::string("file:///%E4%BD%9C%E6%A5%AD%201/a%23b%25.cpp"));
#endif
    LAPILLI_CHECK(lsp::from_uri(lsp::to_uri(path)) == path);
    for (const char* bad : {"untitled:a", "file:///a%2", "file:///a%zz", "file:///a%00b", ""})
        LAPILLI_CHECK(!lsp::from_uri(bad));
}

LAPILLI_TEST("桁を、相手の数え方に直す") {
    const std::string line = "aあ😀b";
    LAPILLI_CHECK_EQ(lsp::to_column(line, 8, Columns::Utf16), std::size_t{4});
    LAPILLI_CHECK_EQ(lsp::from_column(line, 4, Columns::Utf16), std::size_t{8});
    LAPILLI_CHECK_EQ(lsp::from_column(line, 3, Columns::Utf16), std::size_t{4}); // 😀 の途中
    LAPILLI_CHECK_EQ(lsp::from_column(line, 99, Columns::Utf16), line.size());
    LAPILLI_CHECK_EQ(lsp::to_column(line, 99, Columns::Utf16), std::size_t{5});
    LAPILLI_CHECK_EQ(lsp::to_column(line, 8, Columns::Utf8), std::size_t{8});
    LAPILLI_CHECK_EQ(lsp::from_column(line, 99, Columns::Utf8), line.size());
}
