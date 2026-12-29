// Domain: tests
// 構文木から定義を拾う所。
#include "../input.h"
#include "velox/syntax/outline.h"
#include "velox/syntax/tree.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const auto* const grammar = syntax::Grammar::find("C++");
    fuzz::check(grammar != nullptr);
    const auto text = text::Text::from_string(input.rest()).with_counts();
    for (const auto& symbol : syntax::outline(*grammar, text, {}).symbols)
        fuzz::check(symbol.line < text.line_count());
    return 0;
}
