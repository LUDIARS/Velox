// Domain: application
// 音声入力の係。録音と認識を裏で動かし、文字を UI スレッドへ返す。
#pragma once
#include "velox/session/file_session.h"
#include "velox/settings/settings.h"
#include "velox/speech/recognizer.h"
#include "velox/speech/recorder.h"
#include "velox/voice/listener.h"
#include "velox/voice/spoken.h"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace velox::app {

/// Thread-safety: main-thread-only
class Voice {
public:
    enum class Mode : std::uint8_t { Dictate, Command };
    struct Events {
        std::function<void(const std::string&)> phrase; // 口述で確定した文字
        std::function<void(const std::string&)> order;  // 指示として聞いた、全部の文字
        std::function<void(const std::string&)> failed; // 利用者に見せる理由
    };
    /// state は、選んだモデルの場所を覚えておくファイル。
    Voice(const session::Services& services, std::filesystem::path state, Events events);
    ~Voice();
    Voice(const Voice&) = delete;
    Voice& operator=(const Voice&) = delete;

    void configure(const settings::Voice& settings);
    [[nodiscard]] const std::vector<voice::Word>& words() const noexcept { return words_; }
    [[nodiscard]] bool symbols() const noexcept { return settings_.symbols; }
    /// 使うモデルのファイル。決めていなければ空。
    [[nodiscard]] std::filesystem::path model() const;
    void choose_model(const std::filesystem::path& path);

    /// 聞き始める。hint は、出てきそうな言葉を含む文。
    void start(Mode mode, std::string hint);
    /// 録音を終える。話した分は、このあと届く。
    void stop();
    /// 話した分も捨てる。
    void cancel();
    [[nodiscard]] bool recording() const noexcept { return recording_; }
    /// 録音しているか、最後の文字を待っている。
    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] Mode mode() const noexcept { return mode_; }
    /// 確定していない文字。
    [[nodiscard]] const std::string& partial() const noexcept { return partial_; }
    /// 状態の行に出す文。
    [[nodiscard]] std::string status() const;

private:
    void on_text(std::size_t number, bool partial, const std::string& text);
    void end_recording();

    session::Services services_;
    std::filesystem::path state_;
    Events events_;
    settings::Voice settings_;
    std::vector<voice::Word> words_;
    std::filesystem::path chosen_;
    // 録音を始める仕事が終わる前に、この係が無くなることがあるので、分け合って持つ。
    std::shared_ptr<speech::Recognizer> recognizer_;
    std::shared_ptr<voice::Listener> listener_;
    std::shared_ptr<speech::Recorder> recorder_;
    std::size_t number_ = 0;
    bool recording_ = false;
    bool opened_ = false; // マイクが使えるようになった
    bool active_ = false;
    Mode mode_ = Mode::Dictate;
    std::string partial_;
    std::string heard_; // 指示として聞いた分
};

} // namespace velox::app
