// Domain: tests
// 話した言葉を、記号や操作に直す所。
#include "../input.h"
#include "velox/voice/spoken.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const std::string said = input.rest();
    static_cast<void>(voice::to_code(said));
    static_cast<void>(voice::parse_order(said, true));
    static_cast<void>(voice::named(voice::cleaned(said)));
    fuzz::check(voice::folded(said) == voice::folded(voice::folded(said)));
    return 0;
}
