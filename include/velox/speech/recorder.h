// Domain: speech
// マイクの音を取り込む。音はこのコンピューターの外へ出さない。
#pragma once
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace velox::speech {

enum class RecorderError : std::uint8_t { NoDevice, Denied, Failed };
[[nodiscard]] std::string_view to_string(RecorderError error) noexcept;

/// 作ってから壊すまでの間、録音する。
/// Thread-safety: externally-synchronized
class Recorder {
public:
    /// 16kHz モノラルの標本を、録音のスレッドから渡す。すぐに戻ること。
    using Feed = std::function<void(std::span<const float>)>;
    /// 始まるまで待つので、UI スレッドからは呼ばない。
    [[nodiscard]] static std::expected<std::unique_ptr<Recorder>, RecorderError> start(Feed feed);
    /// feed の呼び出しが終わるのを待つ。
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

private:
    struct Impl;
    explicit Recorder(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::speech
