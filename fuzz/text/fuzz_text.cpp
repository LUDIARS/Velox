// Domain: tests
// でたらめな編集を、本文 (断片の木) と、ただの文字列の両方に行い、同じになることを確かめる。
#include "../input.h"
#include "velox/text/text.h"

using velox::text::Text;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    velox::fuzz::Input input(data, size);
    std::string plain(input.bytes(200));
    Text text = Text::from_string(plain).with_counts();
    std::vector<std::pair<Text, std::string>> history;
    while (!input.empty() && history.size() < 64) {
        history.emplace_back(text, plain);
        const std::size_t at = input.number(plain.size());
        const std::size_t end = std::min(plain.size(), at + input.number(40));
        const auto added = input.bytes(input.number(60));
        text = text.replace(at, end, added);
        plain.replace(at, end - at, added);
        velox::fuzz::check(text.size() == plain.size());
        velox::fuzz::check(text.str() == plain);
    }
    // 前の版は、あとの編集で変わらない。
    for (const auto& [old, expected] : history) velox::fuzz::check(old.str() == expected);
    if (!text.counted()) return 0;
    std::size_t line = 0;
    velox::fuzz::check(text.line_start(0) == 0);
    for (std::size_t at = 0; at < plain.size(); ++at) {
        velox::fuzz::check(text.line_of(at) == line);
        velox::fuzz::check(text.find_newline(at, plain.size()) ==
                           std::min(plain.find('\n', at), std::string::npos));
        if (plain[at] == '\n') velox::fuzz::check(text.line_start(++line) == at + 1);
    }
    velox::fuzz::check(text.line_count() == line + 1);
    return 0;
}
