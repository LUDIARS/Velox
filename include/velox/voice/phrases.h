// Domain: voice
// 録音から、話している区間を切り出す。静かな所で区切り、声の無い音は認識に渡さない。
#pragma once
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace velox::voice {

inline constexpr std::size_t kRate = 16'000; // 1 秒の標本の数。モノラル

/// Thread-safety: externally-synchronized
class PhraseSplitter {
public:
    /// 録音の続き。
    void add(std::span<const float> samples);
    /// もう続きは無い。話しかけの区間も、終わったものとする。
    void finish();
    /// 話し終わった区間を、古いものから 1 つ取り出す。
    [[nodiscard]] std::optional<std::vector<float>> take();
    [[nodiscard]] bool has_ended() const noexcept { return !ended_.empty(); }
    /// まだ話している区間。話していなければ空。
    [[nodiscard]] std::span<const float> current() const noexcept {
        return speaking_ ? std::span<const float>(open_) : std::span<const float>();
    }
    void clear();

private:
    void add_frame();
    void end_phrase();

    std::vector<float> frame_;              // 判定する 1 こまに満たない分
    std::vector<float> open_;               // 話している区間。話していない間は、直前の少しの音
    std::vector<std::vector<float>> ended_; // 古い順
    std::vector<float> levels_;             // 最近の大きさ。周りの音の大きさを知るため
    std::size_t next_level_ = 0;
    std::size_t loud_ = 0;  // 続けて声だったこまの数
    std::size_t quiet_ = 0; // 続けて静かだったこまの数
    bool speaking_ = false;
};

} // namespace velox::voice
