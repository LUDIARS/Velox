// Domain: tests
// でたらめなバイト列から、数や文字を取り出す。
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace velox::fuzz {

/// 成り立たなければ止める。libFuzzer がその入力を残す。
inline void check(bool holds) {
    if (!holds) std::abort();
}

/// Thread-safety: externally-synchronized
class Input {
public:
    Input(const std::uint8_t* data, std::size_t size) : bytes_(data, data + size) {}

    [[nodiscard]] bool empty() const noexcept { return at_ >= bytes_.size(); }
    /// 0 から most まで。
    std::size_t number(std::size_t most) {
        std::size_t value = 0;
        for (int i = 0; i < 2 && !empty(); ++i)
            value = value * 256 + static_cast<unsigned char>(bytes_[at_++]);
        return most == 0 ? 0 : value % (most + 1);
    }
    std::string bytes(std::size_t most) {
        const std::size_t count = std::min(most, bytes_.size() - std::min(at_, bytes_.size()));
        std::string out = bytes_.substr(std::min(at_, bytes_.size()), count);
        at_ += count;
        return out;
    }
    std::string rest() { return bytes(bytes_.size()); }

private:
    std::string bytes_;
    std::size_t at_ = 0;
};

} // namespace velox::fuzz
