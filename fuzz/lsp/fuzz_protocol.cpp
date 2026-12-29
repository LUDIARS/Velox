// Domain: tests
// 言語サーバーから届くものを読む所。
#include "../input.h"
#include "velox/lsp/protocol.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    // 届き方 (切れ目) が違っても、同じに分ける。
    const std::size_t cut = input.number(100);
    const std::string all = input.rest();
    std::string whole;
    std::string parts;
    const auto take = [](lsp::Frames& frames, std::string& out) {
        while (const auto body = frames.next()) out += *body + "|";
    };
    lsp::Frames one;
    one.add(all);
    take(one, whole);
    lsp::Frames two;
    two.add(std::string_view(all).substr(0, cut));
    take(two, parts);
    two.add(std::string_view(all).substr(std::min(cut, all.size())));
    take(two, parts);
    fuzz::check(whole == parts);

    if (const auto path = lsp::from_uri(all)) static_cast<void>(lsp::to_uri(*path));
    for (const auto columns : {lsp::Columns::Utf8, lsp::Columns::Utf16})
        for (std::size_t column = 0; column < 9; ++column) {
            const std::size_t at = lsp::from_column(all, column, columns);
            fuzz::check(at <= all.size() && lsp::to_column(all, at, columns) <= column);
        }
    return 0;
}
