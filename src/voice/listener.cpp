// Domain: voice
#include "velox/voice/listener.h"

#include <utility>

namespace velox::voice {
namespace {

constexpr std::size_t kFirst = kRate / 2;     // 最初の途中の文字を出すまでの長さ
constexpr std::size_t kStep = kRate * 6 / 10; // 次の途中の文字までに伸びる長さ

} // namespace

Listener::Listener(Recognize recognize, ListenerEvents events, std::chrono::milliseconds idle_after)
    : recognize_(std::move(recognize)),
      events_(std::move(events)),
      idle_after_(idle_after),
      thread_([this] { run(); }) {}

Listener::~Listener() {
    {
        const std::scoped_lock lock(mutex_);
        quit_ = true;
        partial_.cancel();
        phrase_.cancel();
    }
    wake_.notify_one();
    thread_.join();
}

std::size_t Listener::start() {
    std::size_t number = 0;
    {
        const std::scoped_lock lock(mutex_);
        partial_.cancel();
        phrase_.cancel();
        splitter_.clear();
        before_.clear();
        heard_ = 0;
        stopping_ = false;
        listening_ = true;
        prepare_ = true;
        number = ++number_;
    }
    wake_.notify_one();
    return number;
}

void Listener::feed(std::span<const float> samples) {
    {
        const std::scoped_lock lock(mutex_);
        if (!listening_) return;
        splitter_.add(samples);
        // 話し終わったら、途中の表示より、確定した文字を急ぐ。
        if (splitter_.has_ended()) partial_.cancel();
    }
    wake_.notify_one();
}

void Listener::stop() {
    {
        const std::scoped_lock lock(mutex_);
        if (!listening_) return;
        listening_ = false;
        stopping_ = true;
        splitter_.finish();
        partial_.cancel();
    }
    wake_.notify_one();
}

void Listener::cancel() {
    {
        const std::scoped_lock lock(mutex_);
        listening_ = false;
        stopping_ = false;
        splitter_.clear();
        partial_.cancel();
        phrase_.cancel();
    }
    wake_.notify_one(); // 使われなくなってからの時間を測り始める
}

Listener::Next Listener::wait() {
    std::unique_lock lock(mutex_);
    for (;;) {
        if (quit_) return {};
        Next next{.work = Work::Quit, .number = number_, .speech = {}};
        next.speech.before = before_;
        if (std::exchange(prepare_, false)) {
            used_ = true;
            next.work = Work::Prepare;
            return next;
        }
        if (auto phrase = splitter_.take()) {
            phrase_ = {};
            heard_ = 0;
            used_ = true;
            next.work = Work::Phrase;
            next.speech.samples = std::move(*phrase);
            next.speech.cancel = phrase_;
            return next;
        }
        if (std::exchange(stopping_, false)) {
            next.work = Work::Finished;
            return next;
        }
        const auto current = splitter_.current();
        if (listening_ && current.size() >= (heard_ == 0 ? kFirst : heard_ + kStep)) {
            partial_ = {};
            heard_ = current.size();
            used_ = true;
            next.work = Work::Partial;
            next.speech.samples.assign(current.begin(), current.end());
            next.speech.partial = true;
            next.speech.cancel = partial_;
            return next;
        }
        if (listening_ || !used_) {
            wake_.wait(lock);
        } else if (wake_.wait_for(lock, idle_after_) == std::cv_status::timeout && !listening_) {
            used_ = false;
            next.work = Work::Idle;
            return next;
        }
    }
}

void Listener::run() noexcept {
    for (;;) {
        auto next = wait();
        if (next.work == Work::Quit) return;
        if (next.work == Work::Idle) {
            events_.idle();
            continue;
        }
        if (next.work == Work::Finished) {
            events_.finished(next.number);
            continue;
        }
        auto text = recognize_(next.speech);
        if (next.speech.cancel.cancelled()) continue;
        if (!text) {
            events_.failed(next.number, std::move(text.error()));
        } else if (next.speech.partial) {
            events_.partial(next.number, std::move(*text));
        } else if (next.work == Work::Phrase) {
            {
                const std::scoped_lock lock(mutex_);
                if (number_ == next.number) before_ = *text;
            }
            events_.phrase(next.number, std::move(*text));
        }
    }
}

} // namespace velox::voice
