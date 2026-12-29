// Domain: tests
// 検索の結果の一覧を読み戻す所。
#include "../input.h"
#include "velox/project/grep.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const std::string listing = input.rest();
    const auto all = project::parse_results(listing);
    fuzz::check(all.size() <= listing.size() + 1);
    const auto text = text::Text::from_string(listing);
    for (std::size_t at = 0; at <= listing.size(); at += 7)
        static_cast<void>(project::location_at(text, at));
    return 0;
}
