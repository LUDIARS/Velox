// Domain: application
#include "app.h"
#include "bench.h"
#include "options.h"
#include "velox/platform/window.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace {

int start(const std::vector<std::filesystem::path>& arguments) {
    using namespace velox;
    const auto options = app::parse_options(arguments);
    if (!options) {
        platform::show_failure(options.error());
        return 2;
    }
    auto created = app::App::create(*options);
    if (!created) {
        platform::show_failure("Velox: " + created.error());
        return 1;
    }
    auto& editor = **created;
    const auto result =
        options->mode == app::Mode::BenchOpen   ? app::bench_open(editor, options->files.front())
        : options->mode == app::Mode::BenchKeys ? app::bench_keys(editor, options->files.front())
                                                : editor.run();
    if (result) return 0;
    platform::show_failure("Velox: " + result.error());
    return 1;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 16);
    try {
        return start({argv + 1, argv + argc});
    } catch (const std::exception& error) {
        velox::platform::show_failure(std::string("Velox: ") + error.what());
        return 1;
    }
}
