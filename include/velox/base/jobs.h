// Domain: foundation
// 裏の仕事。UI スレッドを待たせない処理をワーカーに渡し、結果を UI の受信箱へ返す。
#pragma once
#include <atomic>
#include <concepts>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace velox::base {

/// 仕事の優先度。小さいほど先に動く。
enum class Priority : unsigned char { High, Normal, Low };

/// 途中で打ち切るための旗。コピーは同じ旗を指す。
/// Thread-safety: thread-safe
class CancelFlag {
public:
    void cancel() const noexcept { flag_->store(true, std::memory_order_relaxed); }
    [[nodiscard]] bool cancelled() const noexcept { return flag_->load(std::memory_order_relaxed); }

private:
    std::shared_ptr<std::atomic<bool>> flag_ = std::make_shared<std::atomic<bool>>(false);
};

/// 優先度付きのワーカープール。
/// Thread-safety: thread-safe。仕事の中から submit と parallel_for を呼んでよい。
class JobPool {
public:
    /// threads が 0 なら (論理コア数 − 1)、最低 1。
    explicit JobPool(std::size_t threads = 0);
    ~JobPool();
    JobPool(const JobPool&) = delete;
    JobPool& operator=(const JobPool&) = delete;

    void submit(Priority priority, std::function<void()> job);
    [[nodiscard]] std::size_t size() const noexcept { return threads_.size(); }

    /// 0..count-1 を呼び出し側のスレッドとワーカーで分けて実行し、全部終わるまで待つ。
    /// 空いているワーカーが無くても、呼び出し側だけで必ず終わる。body は例外を投げない。
    template <std::invocable<std::size_t> Body>
    void parallel_for(std::size_t count, Priority priority, const Body& body) {
        run_parallel(count, priority, [&body](std::size_t i) { body(i); });
    }

private:
    void run_parallel(std::size_t count, Priority priority,
                      const std::function<void(std::size_t)>& body);
    void work() noexcept;

    std::mutex mutex_; // queues_ と stopping_ を守る
    std::condition_variable wake_;
    std::deque<std::function<void()>> queues_[3];
    bool stopping_ = false;
    std::vector<std::thread> threads_;
};

/// ワーカーから UI スレッドへ結果を届ける受信箱。UI は毎フレームの頭で drain する。
/// Thread-safety: thread-safe (drain は UI スレッドだけ)
class Mailbox {
public:
    /// wake は投函のたびに投函側のスレッドで呼ばれる (イベントループを起こす)。
    explicit Mailbox(std::function<void()> wake = {}) : wake_(std::move(wake)) {}

    void post(std::function<void()> message);
    /// 溜まった結果を届いた順に実行し、件数を返す。
    std::size_t drain();

private:
    std::mutex mutex_; // messages_ を守る
    std::vector<std::function<void()>> messages_;
    std::function<void()> wake_;
};

} // namespace velox::base
