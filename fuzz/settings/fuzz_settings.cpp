// Domain: tests
// 設定ファイルを読む所。
#include "../input.h"
#include "velox/settings/settings.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    static_cast<void>(settings::parse(input.rest()));
    return 0;
}
