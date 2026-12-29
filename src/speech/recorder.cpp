// Domain: speech
#include "velox/speech/recorder.h"

#include "velox/voice/phrases.h"

#include <miniaudio.h>

#include <utility>

namespace velox::speech {

struct Recorder::Impl {
    Feed feed;
    ma_device device{};
    bool open = false;

    Impl() = default;
    ~Impl() {
        if (open) ma_device_uninit(&device);
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
};

namespace {

void on_samples(ma_device* device, void*, const void* input, ma_uint32 frames) {
    const auto* const feed = static_cast<const Recorder::Feed*>(device->pUserData);
    if (input != nullptr) (*feed)({static_cast<const float*>(input), frames});
}

RecorderError error_of(ma_result result) noexcept {
    switch (result) {
        case MA_ACCESS_DENIED: return RecorderError::Denied;
        case MA_NO_DEVICE:
        case MA_NO_BACKEND:
        case MA_DOES_NOT_EXIST: return RecorderError::NoDevice;
        default: return RecorderError::Failed;
    }
}

} // namespace

std::string_view to_string(RecorderError error) noexcept {
    switch (error) {
        case RecorderError::NoDevice: return "マイクが見つかりません";
        case RecorderError::Denied:
            return "マイクを使えません。OS の設定で、アプリにマイクを許してください";
        case RecorderError::Failed: return "録音を始められません";
    }
    return "録音を始められません";
}

Recorder::Recorder(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Recorder::~Recorder() = default;

std::expected<std::unique_ptr<Recorder>, RecorderError> Recorder::start(Feed feed) {
    auto impl = std::make_unique<Impl>();
    impl->feed = std::move(feed);
    ma_device_config config = ma_device_config_init(ma_device_type_capture);
    config.capture.format = ma_format_f32;
    config.capture.channels = 1;
    config.sampleRate = static_cast<ma_uint32>(voice::kRate);
    config.periodSizeInMilliseconds = 20;
    config.dataCallback = on_samples;
    config.pUserData = &impl->feed;
    if (const auto result = ma_device_init(nullptr, &config, &impl->device); result != MA_SUCCESS)
        return std::unexpected(error_of(result));
    impl->open = true;
    // 使える仕組みが無いときに miniaudio が選ぶ、音の出ない装置は断る。
    if (impl->device.pContext->backend == ma_backend_null)
        return std::unexpected(RecorderError::NoDevice);
    if (const auto result = ma_device_start(&impl->device); result != MA_SUCCESS)
        return std::unexpected(error_of(result));
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): 非公開のコンストラクター (§C2.2)
    return std::unique_ptr<Recorder>(new Recorder(std::move(impl)));
}

} // namespace velox::speech
