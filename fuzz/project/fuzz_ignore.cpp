// Domain: tests
// .gitignore を読む所。
#include "../input.h"
#include "velox/project/ignore.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const std::string path = input.bytes(40);
    const auto rules = project::IgnoreRules::parse(input.rest());
    static_cast<void>(rules.ignored(path, true));
    return 0;
}
