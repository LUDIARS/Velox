// Domain: tests
// Markdown から、スクリプトの入った HTML が出ないことを確かめる。
#include "../input.h"
#include "velox/markdown/markdown.h"
#include "velox/syntax/language.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const std::string source = input.rest();
    const auto blocks = markdown::render(source, [](std::string_view) {
        static const auto kRules = syntax::known_rules("C++");
        return &kRules;
    });
    for (const auto& block : blocks) {
        fuzz::check(block.begin <= source.size());
        fuzz::check(!block.html.contains("<script"));
        fuzz::check(!block.html.contains("href=\"javascript:"));
    }
    const auto same = markdown::difference(blocks, blocks);
    fuzz::check(same.added == 0 && same.removed == 0);
    return 0;
}
