// Domain: voice
#include "velox/voice/phrases.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace velox::voice {
namespace {

constexpr std::size_t kFrame = kRate / 50;      // 20 ミリ秒
constexpr std::size_t kStart = 3;               // 声が続いたら話し始めとする数
constexpr std::size_t kPause = 35;              // 静かさが続いたら区切る数 (0.7 秒)
constexpr std::size_t kBefore = kRate * 3 / 10; // 話し始めの前に付ける長さ
constexpr std::size_t kAfter = kRate * 2 / 10;  // 話し終わりの後に残す長さ
constexpr std::size_t kLongest = kRate * 27;    // 認識が一度に扱える 30 秒より短くする
constexpr std::size_t kHistory = 100;           // 周りの音を調べる長さ (2 秒)
constexpr float kFaintest = 0.004F;             // これより小さい音は、声としない
constexpr float kAboveNoise = 3;                // 周りの音の何倍から声とするか

float level_of(std::span<const float> samples) {
    float sum = 0;
    for (const float sample : samples) sum += sample * sample;
    return std::sqrt(sum / static_cast<float>(std::max<std::size_t>(samples.size(), 1)));
}

} // namespace

void PhraseSplitter::add(std::span<const float> samples) {
    while (!samples.empty()) {
        const std::size_t count = std::min(kFrame - frame_.size(), samples.size());
        frame_.insert(frame_.end(), samples.begin(),
                      std::next(samples.begin(), static_cast<std::ptrdiff_t>(count)));
        samples = samples.subspan(count);
        if (frame_.size() == kFrame) add_frame();
    }
}

void PhraseSplitter::add_frame() {
    const float level = level_of(frame_);
    if (levels_.size() < kHistory)
        levels_.push_back(level);
    else
        levels_[next_level_++ % kHistory] = level;
    // 話している間も小さな音の切れ目があるので、最近の小さい方を周りの音とみなす。
    auto sorted = levels_;
    const auto tenth = std::next(sorted.begin(), static_cast<std::ptrdiff_t>(sorted.size() / 10));
    std::ranges::nth_element(sorted, tenth);
    // 録り始めは周りの音が分からないので、声そのものを周りの音と間違えないように上限を置く。
    const float noise = std::min(*tenth, kFaintest * 4);
    const bool voice = level > std::max(kFaintest, noise * kAboveNoise);
    loud_ = voice ? loud_ + 1 : 0;
    quiet_ = voice ? 0 : quiet_ + 1;

    open_.insert(open_.end(), frame_.begin(), frame_.end());
    frame_.clear();
    if (!speaking_) {
        if (loud_ >= kStart)
            speaking_ = true;
        else if (open_.size() > kBefore)
            open_.erase(open_.begin(),
                        std::prev(open_.end(), static_cast<std::ptrdiff_t>(kBefore)));
    } else if (quiet_ >= kPause || open_.size() >= kLongest) {
        end_phrase();
    }
}

void PhraseSplitter::end_phrase() {
    const std::size_t tail = quiet_ * kFrame;
    if (tail > kAfter) open_.resize(open_.size() - (tail - kAfter));
    ended_.push_back(std::exchange(open_, {}));
    speaking_ = false;
    loud_ = 0;
}

void PhraseSplitter::finish() {
    if (speaking_) end_phrase();
    open_.clear();
    frame_.clear();
}

std::optional<std::vector<float>> PhraseSplitter::take() {
    if (ended_.empty()) return std::nullopt;
    auto out = std::move(ended_.front());
    ended_.erase(ended_.begin());
    return out;
}

void PhraseSplitter::clear() { *this = {}; }

} // namespace velox::voice
