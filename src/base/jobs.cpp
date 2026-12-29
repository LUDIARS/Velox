// Domain: foundation
#include "velox/base/jobs.h"

#include "velox/base/log.h"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

namespace velox::base {
namespace {

/// parallel_for の 1 回分。手伝いに来たワーカーが遅れて触っても寿命が切れないよう共有する。
struct ParallelRun {
    std::atomic<std::size_t> next = 0;
    std::atomic<std::size_t> finished = 0;
    std::size_t count = 0;
    const std::function<void(std::size_t)>* body = nullptr; // count 件を取り終えるまで有効
    std::mutex mutex;
    std::condition_variable done;

    void work() {
        while (true) {
            const std::size_t i = next.fetch_add(1);
            if (i >= count) return;
            (*body)(i);
            if (finished.fetch_add(1) + 1 == count) {
                const std::lock_guard lock(mutex);
                done.notify_all();
            }
        }
    }
};

} // namespace

JobPool::JobPool(std::size_t threads) {
    if (threads == 0) {
        const std::size_t cores = std::thread::hardware_concurrency();
        threads = cores > 1 ? cores - 1 : 1;
    }
    threads_.reserve(threads);
    for (std::size_t i = 0; i < threads; ++i) threads_.emplace_back([this] { work(); });
}

JobPool::~JobPool() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    for (auto& thread : threads_) thread.join();
}

void JobPool::submit(Priority priority, std::function<void()> job) {
    {
        const std::lock_guard lock(mutex_);
        queues_[static_cast<std::size_t>(priority)].push_back(std::move(job));
    }
    wake_.notify_one();
}

void JobPool::work() noexcept {
    while (true) {
        std::function<void()> job;
        {
            std::unique_lock lock(mutex_);
            const auto pending = [this] {
                return std::ranges::find_if(queues_,
                                            [](const auto& queue) { return !queue.empty(); });
            };
            wake_.wait(lock, [&] { return stopping_ || pending() != std::end(queues_); });
            if (stopping_) return;
            auto* queue = pending();
            job = std::move(queue->front());
            queue->pop_front();
        }
        try {
            job();
        } catch (const std::exception& error) {
            log_error(std::string("worker job failed: ") + error.what());
        } catch (...) {
            log_error("worker job failed");
        }
    }
}

void JobPool::run_parallel(std::size_t count, Priority priority,
                           const std::function<void(std::size_t)>& body) {
    if (count == 0) return;
    auto run = std::make_shared<ParallelRun>();
    run->count = count;
    run->body = &body;
    const std::size_t helpers = std::min(count - 1, threads_.size());
    for (std::size_t i = 0; i < helpers; ++i) submit(priority, [run] { run->work(); });
    run->work();
    std::unique_lock lock(run->mutex);
    run->done.wait(lock, [&] { return run->finished.load() == count; });
}

void Mailbox::post(std::function<void()> message) {
    {
        const std::lock_guard lock(mutex_);
        messages_.push_back(std::move(message));
    }
    if (wake_) wake_();
}

std::size_t Mailbox::drain() {
    std::vector<std::function<void()>> batch;
    {
        const std::lock_guard lock(mutex_);
        batch.swap(messages_);
    }
    for (auto& message : batch) message();
    return batch.size();
}

} // namespace velox::base
