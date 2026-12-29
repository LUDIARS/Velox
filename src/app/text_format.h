// Domain: application
// 画面に出す数の書き方。
#pragma once
#include <string>

namespace velox::app {

/// 1234567 を 1,234,567 と書く。
[[nodiscard]] inline std::string grouped(std::size_t value) {
    std::string out = std::to_string(value);
    for (std::size_t at = out.size(); at > 3;) {
        at -= 3;
        out.insert(at, 1, ',');
    }
    return out;
}

} // namespace velox::app
