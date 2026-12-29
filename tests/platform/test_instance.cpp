// Domain: platform
#include "velox/platform/instance.h"

#include <lapilli/test/check.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace velox::platform;
using namespace std::chrono_literals;

LAPILLI_TEST("後から来たものの頼みを、まとめて来ても 1 つずつ受ける") {
    // 本物の Velox が動いている所では、混ざるので確かめない。
    auto listener = RequestListener::claim();
    if (!listener) return;
    LAPILLI_CHECK(!RequestListener::claim()); // 受けるのは 1 つだけ

    const auto folder = std::filesystem::temp_directory_path();
    std::mutex mutex; // got を守る
    std::condition_variable wake;
    std::vector<OpenRequest> got;
    std::vector<std::thread> senders;
    std::atomic<int> accepted = 0;
    constexpr int kSenders = 5;
    for (int i = 0; i < kSenders; ++i)
        senders.emplace_back([&, i] {
            const OpenRequest request{
                .files = {folder / std::filesystem::path(u8"日本語 の名前.txt"),
                          folder / (std::to_string(i) + ".txt")},
                .line = static_cast<std::size_t>(i)};
            if (hand_over(request)) ++accepted;
        });
    std::this_thread::sleep_for(50ms); // 受け始める前に来たものも待たせておける
    listener->start([&](OpenRequest request) {
        const std::scoped_lock lock(mutex);
        got.push_back(std::move(request));
        wake.notify_all();
    });
    for (auto& sender : senders) sender.join();
    {
        std::unique_lock lock(mutex);
        LAPILLI_CHECK(wake.wait_for(lock, 10s, [&] { return got.size() == kSenders; }));
        for (const auto& request : got) {
            LAPILLI_CHECK_EQ(request.files.size(), std::size_t{2});
            LAPILLI_CHECK(request.files[1].filename() == std::to_string(request.line) + ".txt");
        }
    }
    LAPILLI_CHECK_EQ(accepted.load(), kSenders);
    LAPILLI_CHECK(!hand_over({.files = {folder / "a\nb"}, .line = 0}));
    listener.reset();
    LAPILLI_CHECK(!hand_over({})); // 誰も受けていない
}
