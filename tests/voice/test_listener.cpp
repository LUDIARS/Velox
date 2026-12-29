// Domain: voice
#include "velox/voice/listener.h"

#include <lapilli/test/check.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

using namespace velox::voice;
using namespace std::chrono_literals;

namespace {

/// 声の代わりの音。
std::vector<float> tone(double seconds, float loudness = 0.2F) {
    std::vector<float> out(static_cast<std::size_t>(seconds * kRate));
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = loudness * std::sin(static_cast<float>(i) * 0.1F);
    return out;
}
std::vector<float> silence(double seconds) { return tone(seconds, 0.001F); }

/// 届いた知らせを覚えて、待てるようにする。
/// Thread-safety: thread-safe
class Heard {
public:
    ListenerEvents events() {
        return {
            .partial = [this](std::size_t number, std::string text) { add("途中", number, text); },
            .phrase = [this](std::size_t number, std::string text) { add("確定", number, text); },
            .finished = [this](std::size_t number) { add("終わり", number, {}); },
            .failed = [this](std::size_t number, std::string text) { add("失敗", number, text); },
            .idle = [this] { add("手放す", 0, {}); }};
    }
    bool wait_for(const std::string& what) {
        std::unique_lock lock(mutex_);
        return wake_.wait_for(lock, 20s, [&] { return std::ranges::contains(all_, what); });
    }
    std::vector<std::string> all() {
        const std::scoped_lock lock(mutex_);
        return all_;
    }

private:
    void add(const std::string& kind, std::size_t number, const std::string& text) {
        {
            const std::scoped_lock lock(mutex_);
            all_.push_back(kind + std::to_string(number) + text);
        }
        wake_.notify_all();
    }
    std::mutex mutex_; // all_ を守る
    std::condition_variable wake_;
    std::vector<std::string> all_;
};

} // namespace

LAPILLI_TEST("静かな所で区切る") {
    PhraseSplitter splitter;
    splitter.add(silence(1));
    LAPILLI_CHECK(splitter.current().empty() && !splitter.has_ended());
    splitter.add(tone(1));
    LAPILLI_CHECK(!splitter.current().empty());
    splitter.add(silence(0.3)); // 短い切れ目では区切らない
    splitter.add(tone(0.5));
    LAPILLI_CHECK(!splitter.has_ended());
    splitter.add(silence(1));
    const auto first = splitter.take();
    LAPILLI_CHECK(first.has_value());
    // 話した 1.8 秒に、前後の少しの音が付く。
    const double seconds = first ? static_cast<double>(first->size()) / kRate : 0;
    LAPILLI_CHECK(seconds > 1.8 && seconds < 2.5);
    LAPILLI_CHECK(!splitter.take());
    splitter.add(tone(0.5));
    splitter.finish();
    LAPILLI_CHECK(splitter.take().has_value());
    LAPILLI_CHECK(!splitter.take());
}

LAPILLI_TEST("続く雑音は渡さず、長い話は途中で区切る") {
    PhraseSplitter splitter;
    splitter.add(tone(3, 0.01F)); // 小さく続く音は、声としない
    splitter.finish();
    std::size_t noise = 0;
    while (splitter.take()) ++noise;
    LAPILLI_CHECK(noise <= 1); // 続く音だと分かるまでの分は、渡すことがある
    splitter.clear();
    splitter.add(tone(60));
    const auto first = splitter.take();
    LAPILLI_CHECK(first && first->size() < 30 * kRate);
}

LAPILLI_TEST("途中の文字のあとに、確定した文字を返す") {
    Heard heard;
    std::vector<std::string> before;
    Listener listener(
        [&](const Speech& speech) -> std::expected<std::string, std::string> {
            if (!speech.partial && !speech.samples.empty()) before.push_back(speech.before);
            return speech.partial ? "a" : "b";
        },
        heard.events());
    LAPILLI_CHECK_EQ(listener.start(), std::size_t{1});
    listener.feed(tone(1));
    LAPILLI_CHECK(heard.wait_for("途中1a"));
    listener.feed(silence(1));
    LAPILLI_CHECK(heard.wait_for("確定1b"));
    listener.feed(tone(0.4));
    listener.stop();
    LAPILLI_CHECK(heard.wait_for("終わり1"));
    const auto all = heard.all();
    LAPILLI_CHECK_EQ(std::ranges::count(all, "確定1b"), std::ptrdiff_t{2});
    LAPILLI_CHECK_EQ(all.back(), std::string("終わり1"));
    LAPILLI_CHECK((before == std::vector<std::string>{"", "b"})); // 前の結果を渡す
}

LAPILLI_TEST("取り消した分は届かず、失敗は理由が届く") {
    Heard heard;
    Listener listener(
        [&](const Speech& speech) -> std::expected<std::string, std::string> {
            if (speech.samples.empty()) return "";
            if (speech.samples.size() > kRate) return std::unexpected(std::string("だめ"));
            while (!speech.cancel.cancelled()) std::this_thread::sleep_for(1ms);
            return "遅い";
        },
        heard.events(), 50ms);
    listener.start();
    listener.feed(tone(0.6));
    listener.cancel(); // 認識の途中でも、すぐに戻り、結果は届かない
    listener.stop();
    listener.start();
    listener.feed(tone(2));
    LAPILLI_CHECK(heard.wait_for("失敗2だめ"));
    listener.cancel();
    LAPILLI_CHECK(heard.wait_for("手放す0")); // しばらく使わなければ、モデルを手放せる
    for (const auto& one : heard.all()) LAPILLI_CHECK(!one.contains("遅い"));
}
