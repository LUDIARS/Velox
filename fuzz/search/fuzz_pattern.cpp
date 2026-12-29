// Domain: tests
// 先に探す文字列で行を絞っても、絞らないときと同じ一致になることを確かめる。
#include "../input.h"
#include "velox/search/pattern.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const bool match_case = input.number(1) == 1;
    const std::string source = input.bytes(input.number(40));
    const std::string text = input.rest();
    const auto fast =
        search::Pattern::compile({.text = source, .regex = true, .match_case = match_case});
    // \x のある式では絞らない。{0} なので、式の意味は変わらない。
    const auto plain = search::Pattern::compile(
        {.text = "(?:" + source + ")\\x41{0}", .regex = true, .match_case = match_case});
    if (!fast || !plain || fast->engine() != "RE2" || plain->engine() != "RE2") return 0;
    for (std::size_t at = 0; at <= text.size();) {
        const auto one = fast->find(text, at);
        const auto two = plain->find(text, at);
        fuzz::check(one == two);
        if (!one) break;
        at = one->end;
    }
    return 0;
}
