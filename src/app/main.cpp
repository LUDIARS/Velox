// Domain: application
#include "app.h"
#include "bench.h"
#include "options.h"
#include "velox/base/marks.h"
#include "velox/platform/instance.h"
#include "velox/platform/window.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

int start(const std::vector<std::filesystem::path>& arguments) {
    using namespace velox;
    base::mark("main");
    const auto options = app::parse_options(arguments);
    if (!options) {
        platform::show_failure(options.error());
        return 2;
    }
    // 決まった設定で動かすときは、ほかの Velox と混ぜない。
    const bool shares =
        options->mode == app::Mode::Edit && !options->own_window && options->settings.empty();
    std::unique_ptr<platform::RequestListener> requests;
    if (shares) {
        platform::OpenRequest request{.files = {}, .line = options->line};
        for (const auto& file : options->files) {
            std::error_code error;
            const auto absolute = std::filesystem::absolute(file, error);
            request.files.push_back(error ? file : absolute);
        }
        if (platform::hand_over(request)) return 0;
        requests = platform::RequestListener::claim();
        // 同時に起動したほかの Velox が先に受ける役になったら、そちらに渡す。
        if (!requests && platform::hand_over(request)) return 0;
    }
    if (options->mode == app::Mode::BenchIndex) {
        const auto counted = app::bench_index(options->files.front());
        if (!counted) platform::show_failure("Velox: " + counted.error());
        return counted ? 0 : 1;
    }
    auto created = app::App::create(*options);
    if (!created) {
        platform::show_failure("Velox: " + created.error());
        return 1;
    }
    auto& editor = **created;
    if (requests) editor.serve(std::move(requests));
    const auto result =
        options->mode == app::Mode::BenchOpen    ? app::bench_open(editor, options->files.front())
        : options->mode == app::Mode::BenchKeys  ? app::bench_keys(editor, options->files.front())
        : options->mode == app::Mode::BenchStart ? app::bench_start(editor, options->files.front())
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
