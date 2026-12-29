// Domain: platform
// OpenRequest を、つながった相手に送る形にする。1 行目に行の番号、続けて 1 行に 1 つのパス。
#pragma once
#include "velox/base/wide.h"
#include "velox/platform/instance.h"

#include <algorithm>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>

namespace velox::platform {

inline constexpr std::size_t kLongestRequest = 1024 * 1024;
inline constexpr std::string_view kAccepted = "ok";

/// 1 行に 1 つのパスで送れるか。
[[nodiscard]] inline bool sendable(const OpenRequest& request) {
    return std::ranges::none_of(request.files, [](const std::filesystem::path& file) {
        return base::path_to_utf8(file).contains('\n');
    });
}

[[nodiscard]] inline std::string to_message(const OpenRequest& request) {
    std::string out = "velox 1 " + std::to_string(request.line) + "\n";
    for (const auto& file : request.files) out += base::path_to_utf8(file) + "\n";
    return out + "\n"; // 空の行で終わり
}

/// 読めない形なら空。相対パスは捨てる。
[[nodiscard]] inline std::optional<OpenRequest> parse_message(std::string_view message) {
    constexpr std::string_view kHead = "velox 1 ";
    if (!message.starts_with(kHead) || !message.ends_with("\n\n")) return std::nullopt;
    message.remove_prefix(kHead.size());
    OpenRequest out;
    const char* const last = message.data() + message.size();
    const auto [end, error] = std::from_chars(message.data(), last, out.line);
    if (error != std::errc{} || *end != '\n') return std::nullopt;
    message.remove_prefix(static_cast<std::size_t>(end - message.data()) + 1);
    while (!message.empty()) {
        const std::size_t stop = message.find('\n');
        if (const auto line = message.substr(0, stop); !line.empty())
            if (auto path = base::path_from_utf8(line); path.is_absolute())
                out.files.push_back(std::move(path));
        message.remove_prefix(stop + 1);
    }
    return out;
}

} // namespace velox::platform
