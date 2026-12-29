// Domain: voice
// 録音を受け取りながら、話している間は途中の文字を、話し終わった区間は確定した文字を返す。
#pragma once
#include "velox/base/jobs.h"
#include "velox/voice/phrases.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <expected>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace velox::voice {

/// 認識に渡すもの。
struct Speech {
    std::vector<float> samples;
    std::string before;   // 直前に確定した文字。つながりを保つために使う
    bool partial = false; // 途中の表示に使うだけなので、速さを優先してよい
    base::CancelFlag cancel;
};
/// 文字にする。samples
/// が空なら、使う支度だけをする。できなければ、利用者に見せる理由。専用のスレッドで呼ばれる。
using Recognize = std::function<std::expected<std::string, std::string>(const Speech&)>;

/// 知らせ。どれも専用のスレッドで呼ばれる。number は start が返した番号。
struct ListenerEvents {
    std::function<void(std::size_t number, std::string text)> partial;
    std::function<void(std::size_t number, std::string text)> phrase;
    std::function<void(std::size_t number)> finished; // stop のあと、最後の区間まで済んだ
    std::function<void(std::size_t number, std::string reason)> failed;
    std::function<void()> idle; // しばらく使われていないので、大きなものを手放してよい
};

/// Thread-safety: thread-safe
class Listener {
public:
    Listener(Recognize recognize, ListenerEvents events,
             std::chrono::milliseconds idle_after = std::chrono::minutes(10));
    ~Listener();
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    /// 新しく聞き始める。前の分が残っていれば捨てる。
    std::size_t start();
    void feed(std::span<const float> samples);
    /// 録音を終える。ここまでに話した分は文字にする。
    void stop();
    /// 話した分も捨てて終える。
    void cancel();

private:
    enum class Work : std::uint8_t { Quit, Prepare, Phrase, Partial, Finished, Idle };
    struct Next {
        Work work = Work::Quit;
        std::size_t number = 0;
        Speech speech;
    };
    [[nodiscard]] Next wait();
    void run() noexcept;

    const Recognize recognize_;
    const ListenerEvents events_;
    const std::chrono::milliseconds idle_after_;

    std::mutex mutex_; // 下の、thread_ より前のすべてを守る
    std::condition_variable wake_;
    PhraseSplitter splitter_;
    std::size_t number_ = 0;
    bool listening_ = false; // 録音の続きを受け取っている
    bool stopping_ = false;  // 残りを片付けたら finished を知らせる
    bool quit_ = false;
    bool prepare_ = false;     // 話し終わる前に、モデルを読んでおく
    bool used_ = false;        // idle を知らせたあと、使ったか
    std::size_t heard_ = 0;    // 途中の文字にした長さ
    std::string before_;       // 直前に確定した文字
    base::CancelFlag partial_; // 今している途中の認識
    base::CancelFlag phrase_;  // 今している確定の認識
    std::thread thread_;
};

} // namespace velox::voice
