// Domain: tests
// 設定ファイルの 1 項目だけの書き換え。
#include "../input.h"
#include "velox/settings/edit.h"
#include "velox/settings/settings.h"

using namespace velox;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Input input(data, size);
    const std::string source = input.rest();
    const auto edited = settings::set_value(source, "window", "screen", "\"bare\"");
    if (!edited) return 0;
    fuzz::check(settings::parse(*edited).settings.screen == settings::Screen::Bare);
    // もう一度書いても変わらない。
    fuzz::check(settings::set_value(*edited, "window", "screen", "\"bare\"") == *edited);
    return 0;
}
