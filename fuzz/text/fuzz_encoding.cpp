// Domain: tests
// 文字コードを変換して戻すと、同じ文字になることを確かめる。
#include "../input.h"
#include "velox/text/encoding.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const auto encoding = static_cast<text::Encoding>(input.number(4));
    const std::string bytes = input.rest();
    static_cast<void>(text::detect_encoding(bytes));
    fuzz::check(text::safe_cut(bytes, encoding, bytes.size() / 2) <= bytes.size());
    const std::string decoded = text::decode(bytes, encoding);
    if (const auto encoded = text::encode(decoded, encoding))
        fuzz::check(text::decode(*encoded, encoding) == decoded);
    return 0;
}
