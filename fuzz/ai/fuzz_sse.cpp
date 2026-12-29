// Domain: tests
// 届き方 (切れ目) が違っても、同じ知らせになることを確かめる。
#include "../input.h"
#include "velox/ai/sse.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const std::size_t cut = input.number(100);
    const std::string all = input.rest();
    std::string whole;
    std::string parts;
    const auto to = [](std::string& out) {
        return [&out](std::string_view name, std::string_view text) {
            out.append(name).append("|").append(text).append("\n");
        };
    };
    ai::SseParser one;
    one.feed(all, to(whole));
    ai::SseParser two;
    const std::size_t at = std::min(cut, all.size());
    two.feed(std::string_view(all).substr(0, at), to(parts));
    two.feed(std::string_view(all).substr(at), to(parts));
    fuzz::check(whole == parts);
    return 0;
}
