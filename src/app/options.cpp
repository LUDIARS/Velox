// Domain: application
#include "options.h"

#include "velox/base/wide.h"

#include <charconv>
#include <utility>

namespace velox::app {

std::expected<Options, std::string> parse_options(
    const std::vector<std::filesystem::path>& arguments) {
    constexpr const char* kUsage =
        "velox [ファイル...] [--line 行] [--settings ファイル] [--size 幅x高さ] "
        "[--new-window] [--vsync] "
        "[--validation]\n"
        "velox ファイル --bench       開く時間を測る\n"
        "velox ファイル --bench-keys  キー入力から表示までの時間を測る\n"
        "velox ファイル --bench-start 起動の時間と、開いたときに増えるメモリーを測る\n"
        "velox ファイル --bench-index 行の数え方ごとの時間を測る\n";
    Options options;
    const auto number = [](std::string_view text) {
        std::size_t value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        return error == std::errc{} && end == text.data() + text.size() ? value : 0;
    };
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string argument = base::path_to_utf8(arguments[i]);
        const bool has_value = i + 1 < arguments.size();
        if (argument == "--bench")
            options.mode = Mode::BenchOpen;
        else if (argument == "--bench-keys")
            options.mode = Mode::BenchKeys;
        else if (argument == "--bench-start")
            options.mode = Mode::BenchStart;
        else if (argument == "--bench-index")
            options.mode = Mode::BenchIndex;
        else if (argument == "--new-window")
            options.own_window = true;
        else if (argument == "--validation")
            options.validation = true;
        else if (argument == "--vsync")
            options.vsync = true;
        else if (argument == "--settings" && has_value)
            options.settings = arguments[++i];
        else if (argument == "--line" && has_value) {
            options.line = number(base::path_to_utf8(arguments[++i]));
            if (options.line == 0) return std::unexpected(std::string(kUsage));
        } else if (argument == "--size" && has_value) {
            const std::string size = base::path_to_utf8(arguments[++i]);
            const std::size_t x = size.find('x');
            const std::size_t width =
                x == std::string::npos ? 0 : number(std::string_view(size).substr(0, x));
            const std::size_t height =
                x == std::string::npos ? 0 : number(std::string_view(size).substr(x + 1));
            if (width < 100 || height < 100 || width > 16384 || height > 16384)
                return std::unexpected(std::string(kUsage));
            options.width = static_cast<int>(width);
            options.height = static_cast<int>(height);
        } else if (argument.starts_with("--"))
            return std::unexpected(std::string(kUsage));
        else
            options.files.push_back(arguments[i]);
    }
    if (options.mode != Mode::Edit && options.files.size() != 1)
        return std::unexpected(std::string(kUsage));
    return options;
}

} // namespace velox::app
