// Domain: tests
// 設定に書かれた URL を読む所。
#include "../input.h"
#include "velox/net/http.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    static_cast<void>(net::parse_url(input.rest()));
    return 0;
}
