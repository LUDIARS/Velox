// Domain: application
#include "voice.h"

#include "velox/base/log.h"
#include "velox/base/wide.h"
#include "velox/text/mapped_file.h"

#include <fstream>
#include <system_error>
#include <utility>

namespace velox::app {

Voice::Voice(const session::Services& services, std::filesystem::path state, Events events)
    : services_(services), state_(std::move(state)), events_(std::move(events)) {
    std::ifstream file(state_, std::ios::binary);
    for (std::string line; std::getline(file, line);)
        if (line.starts_with("model ")) chosen_ = base::path_from_utf8(line.substr(6));
}

Voice::~Voice() {
    if (listener_) listener_->cancel();
}

void Voice::configure(const settings::Voice& settings) {
    settings_ = settings;
    words_.clear();
    for (const auto& [said, typed] : settings.words) words_.push_back({said, typed});
}

std::filesystem::path Voice::model() const {
    return settings_.model.empty() ? chosen_ : base::path_from_utf8(settings_.model);
}

void Voice::choose_model(const std::filesystem::path& path) {
    chosen_ = path;
    settings_.model.clear(); // 設定に書いた場所より、いま選んだものを使う
    std::error_code ignored;
    std::filesystem::create_directories(state_.parent_path(), ignored);
    const auto written = text::write_file(
        state_, "model " + base::path_to_utf8(std::filesystem::absolute(path)) + "\n");
    if (!written)
        base::log_error("音声の設定を残せません: " + std::string(text::to_string(written.error())));
}

void Voice::start(Mode mode, std::string hint) {
    if (!recognizer_) recognizer_ = std::make_shared<speech::Recognizer>();
    recognizer_->configure(
        {.model = model(), .language = settings_.language, .hint = std::move(hint)});
    if (!listener_) {
        const auto post = [&mailbox = services_.mailbox](auto action) {
            mailbox.post(std::move(action));
        };
        listener_ = std::make_shared<voice::Listener>(
            [recognizer = recognizer_](const voice::Speech& speech) {
                return recognizer->recognize(speech);
            },
            voice::ListenerEvents{
                .partial =
                    [this, post](std::size_t number, const std::string& text) {
                        post([this, number, text] { on_text(number, true, text); });
                    },
                .phrase =
                    [this, post](std::size_t number, const std::string& text) {
                        post([this, number, text] { on_text(number, false, text); });
                    },
                .finished =
                    [this, post](std::size_t number) {
                        post([this, number] {
                            if (number != number_ || !active_) return;
                            active_ = false;
                            partial_.clear();
                            if (mode_ == Mode::Command) events_.order(std::exchange(heard_, {}));
                        });
                    },
                .failed =
                    [this, post](std::size_t number, const std::string& reason) {
                        post([this, number, reason] {
                            if (number != number_ || !active_) return;
                            cancel();
                            events_.failed(reason);
                        });
                    },
                .idle = [recognizer = recognizer_] { recognizer->unload(); }});
    }
    end_recording();
    number_ = listener_->start();
    mode_ = mode;
    recording_ = true;
    active_ = true;
    opened_ = false;
    partial_.clear();
    heard_.clear();
    // マイクを開くには少しかかるので、裏で行う。
    services_.pool.submit(base::Priority::High, [this, services = services_, number = number_,
                                                 listener = listener_] {
        auto started = speech::Recorder::start(
            [listener](std::span<const float> samples) { listener->feed(samples); });
        services.mailbox.post(
            [this, number,
             recorder = started ? std::shared_ptr<speech::Recorder>(std::move(*started)) : nullptr,
             reason = started ? std::string() : std::string(speech::to_string(started.error()))] {
                if (number != number_ || !recording_) {
                    return; // もう聞いていない。recorder はここで閉じる
                }
                if (!recorder) {
                    cancel();
                    events_.failed(reason);
                    return;
                }
                recorder_ = recorder;
                opened_ = true;
            });
    });
}

void Voice::end_recording() {
    recording_ = false;
    // 閉じるのを待つと入力が止まるので、裏で行う。
    if (recorder_)
        services_.pool.submit(
            base::Priority::High,
            [recorder = std::exchange(recorder_, nullptr)]() mutable { recorder.reset(); });
}

void Voice::stop() {
    if (!recording_) return;
    end_recording();
    listener_->stop();
}

void Voice::cancel() {
    if (!active_) return;
    end_recording();
    listener_->cancel();
    active_ = false;
    partial_.clear();
    heard_.clear();
}

void Voice::on_text(std::size_t number, bool partial, const std::string& text) {
    if (number != number_ || !active_) return;
    const std::string said = voice::cleaned(text);
    if (partial) {
        partial_ = said;
        return;
    }
    partial_.clear();
    if (said.empty()) return;
    if (mode_ == Mode::Command)
        heard_ += said;
    else
        events_.phrase(said);
}

std::string Voice::status() const {
    if (!active_) return {};
    if (!recording_) return "文字にしています";
    if (!opened_) return "マイクを開いています";
    std::string out = mode_ == Mode::Command ? "● 指示を聞いています" : "● 聞いています";
    if (mode_ == Mode::Command && !(heard_ + partial_).empty()) out += ": " + heard_ + partial_;
    return out;
}

} // namespace velox::app
