// Domain: application
#include "bench.h"

#include "velox/base/marks.h"
#include "velox/platform/process.h"
#include "velox/text/line_index.h"
#include "velox/text/mapped_file.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>
#include <vector>

namespace velox::app {
namespace {

using namespace std::chrono_literals;

std::string_view log_name(text::Encoding encoding) noexcept {
    switch (encoding) {
        case text::Encoding::ShiftJis: return "SJIS";
        case text::Encoding::Utf16Le:
        case text::Encoding::Utf16Be: return "UTF16";
        default: return "UTF8";
    }
}

/// 画面に出るまで描く。大きさが変わった直後などは 1 回では出ない。
std::expected<render::FrameReport, std::string> present(App& app) {
    for (int attempt = 0; attempt < 10; ++attempt) {
        const auto report = app.draw();
        if (!report || report->presented) return report;
        app.step(false);
    }
    return std::unexpected(std::string("画面に出せません"));
}

/// 数え終わるまで待つ。
bool wait_index(App& app) {
    const auto limit = base::Clock::now() + 30s;
    while (app.file().times().index == 0 && base::Clock::now() < limit) {
        app.step(false);
        std::this_thread::sleep_for(200us);
    }
    return app.file().times().index > 0;
}

} // namespace

std::expected<void, std::string> bench_open(App& app, const std::filesystem::path& path) {
    std::error_code error;
    const auto bytes = std::filesystem::file_size(path, error);
    if (error) return std::unexpected(std::string("計測するファイルを読めません"));
    app.replace_active(path);
    if (const auto ready = app.wait_for_gpu(); !ready) return ready;
    for (int run = 0; run <= 20; ++run) {
        const auto start = base::Clock::now();
        app.replace_active(path);
        const auto opened = base::Clock::now();
        const auto frame = present(app);
        if (!frame) return std::unexpected(frame.error());
        const double total = base::elapsed_ms(start, frame->end);
        const auto& times = app.file().times();
        const double open = base::elapsed_ms(start, opened);
        const double drawn =
            frame->glyph_ms + frame->acquire_ms + frame->submit_ms + frame->present_ms;
        std::printf(
            "open run=%d bytes=%zu encoding=%s estimate=%zu dispatch=0.000000 prepare=%.6f "
            "mmap=%.6f encoding_ms=%.6f split=%.6f "
            "glyph=%.6f submit=%.6f present=%.6f total=%.6f acquire=%.6f text=%zu width=%u "
            "height=%u image=%u images=%u optimal=1 queued=1\n",
            run, static_cast<std::size_t>(bytes), log_name(app.file().encoding()).data(),
            app.file().estimated_lines(), std::max(0.0, open - times.map - times.detect), times.map,
            times.detect, std::max(0.0, total - open - drawn), frame->glyph_ms, frame->submit_ms,
            frame->present_ms, total, frame->acquire_ms, frame->glyphs, frame->width, frame->height,
            frame->image, frame->images);
        if (!wait_index(app)) return std::unexpected(std::string("行を数え終わりません"));
        std::printf("index run=%d lines=%zu index_ms=%.6f\n", run,
                    app.file().document().text().line_count(), app.file().times().index);
        std::printf("count run=%d begin_ms=%.3f count_ms=%.3f\n", run,
                    app.file().times().index_begin,
                    app.file().times().index - app.file().times().index_begin);
        // 数え終わった後の画面も出しておき、次の回に残さない。
        if (const auto after = present(app); !after) return std::unexpected(after.error());
        const auto until = base::Clock::now() + 30ms;
        while (base::Clock::now() < until) {
            app.step(false);
            std::this_thread::sleep_for(1ms);
        }
    }
    std::puts("benchmark complete");
    return {};
}

std::expected<void, std::string> bench_keys(App& app, const std::filesystem::path& path) {
    app.replace_active(path);
    if (const auto ready = app.wait_for_gpu(); !ready) return ready;
    if (!wait_index(app)) return std::unexpected(std::string("行を数え終わりません"));
    const std::size_t lines = app.file().document().text().line_count();
    auto& file = app.file();
    file.document().select(editor::Selection::caret(file.document().text().line_start(lines / 2)));
    file.viewport().center(file.document().text(), file.document().selection().head);
    if (const auto first = present(app); !first) return std::unexpected(first.error());

    using platform::Event;
    using platform::KeyPress;
    using platform::TextInput;
    struct Case {
        std::string name;
        std::vector<Event> events;
    };
    const auto key = [](base::Key code, base::Modifiers modifiers = {}) {
        return Event{KeyPress{code, modifiers, false}, {}};
    };
    const std::vector<Case> cases{
        {"type",
         {Event{TextInput{"a"}, {}}, Event{TextInput{"("}, {}}, Event{TextInput{"漢"}, {}},
          Event{TextInput{" "}, {}}}},
        {"enter", {key(base::Key::Enter)}},
        {"backspace", {key(base::Key::Backspace)}},
        {"undo", {key(base::Key::Z, {.control = true})}},
        {"down", {key(base::Key::Down)}},
        {"pagedown", {key(base::Key::PageDown)}},
    };
    for (const auto& test : cases) {
        std::vector<double> samples;
        constexpr int kSamples = 300;
        for (int i = -10; i < kSamples; ++i) {
            // 実際の入力と同じように、前のフレームが終わってから次の入力が来る。
            std::this_thread::sleep_for(2ms);
            app.step(false);
            Event event = test.events[static_cast<std::size_t>(i + 10) % test.events.size()];
            event.at = base::Clock::now();
            app.handle(event);
            const auto frame = present(app);
            if (!frame) return std::unexpected(frame.error());
            if (i >= 0) samples.push_back(base::elapsed_ms(event.at, frame->end));
        }
        std::ranges::sort(samples);
        const auto at = [&](double portion) {
            return samples[static_cast<std::size_t>(portion *
                                                    static_cast<double>(samples.size() - 1))];
        };
        std::printf("keys case=%s count=%zu median=%.6f p99=%.6f max=%.6f\n", test.name.c_str(),
                    samples.size(), at(0.5), at(0.99), samples.back());
    }
    std::puts("benchmark complete");
    return {};
}

std::expected<void, std::string> bench_start(App& app, const std::filesystem::path& path) {
    app.show();
    base::mark("show");
    app.step(false);
    if (const auto first = present(app); !first) return std::unexpected(first.error());
    base::mark("first_present");
    const auto now = base::Clock::now();
    const double age = platform::process_age_ms();
    if (const auto ready = app.wait_for_gpu(); !ready) return ready;
    if (const auto first = present(app); !first) return std::unexpected(first.error());
    base::mark("gpu_present");
    const auto at = [&](base::Time mark) { return age - base::elapsed_ms(mark, now); };
    double started = 0;
    for (const auto& mark : base::marks()) {
        std::printf("phase name=%s at_ms=%.3f\n", mark.name.c_str(), at(mark.at));
        if (mark.name == "first_present") started = at(mark.at);
    }
    const auto rest = [&](std::chrono::milliseconds time) {
        for (const auto until = base::Clock::now() + time; base::Clock::now() < until;) {
            app.step(false);
            std::this_thread::sleep_for(1ms);
        }
        return present(app).has_value();
    };
    // 起動のときの裏の仕事が落ち着いてから、増えた分だけを測る。
    if (!rest(500ms)) return std::unexpected(std::string("画面に出せません"));
    const std::size_t before = platform::private_bytes();
    app.replace_active(path);
    if (!wait_index(app) || !rest(1000ms))
        return std::unexpected(std::string("行を数え終わりません"));
    const std::size_t after = platform::private_bytes();
    constexpr double kMegabyte = 1024 * 1024;
    std::printf("start first_present_ms=%.3f idle_mb=%.1f added_mb=%.1f\n", started,
                static_cast<double>(before) / kMegabyte,
                (static_cast<double>(after) - static_cast<double>(before)) / kMegabyte);
    std::puts("benchmark complete");
    return {};
}

std::expected<void, std::string> bench_index(const std::filesystem::path& path) {
    constexpr int kRuns = 9;
    const std::size_t cores = std::max(1U, std::thread::hardware_concurrency());
    std::vector<std::size_t> widths{1, 4, 8, cores / 2, cores * 3 / 4, cores - 1};
    std::erase_if(widths, [&](std::size_t width) { return width == 0 || width > cores; });
    std::ranges::sort(widths);
    widths.erase(std::ranges::unique(widths).begin(), widths.end());
    for (const std::size_t width : widths) {
        base::JobPool pool(width);
        for (const auto& plan :
             {text::LineIndex::Plan{.batch = text::LineIndex::kChunk, .copy = true},
              text::LineIndex::Plan{.batch = 4 * text::LineIndex::kChunk, .copy = true},
              text::LineIndex::Plan{.batch = 16 * text::LineIndex::kChunk, .copy = true},
              text::LineIndex::Plan{.copy = false}}) {
            std::vector<double> took;
            std::size_t lines = 0;
            for (int run = 0; run <= kRuns; ++run) {
                // エディタで開くときと同じく、毎回マップし直す。最初の 1 回は慣らし。
                const auto file = text::MappedFile::open(path);
                if (!file) return std::unexpected(std::string("計測するファイルを読めません"));
                const auto begin = base::Clock::now();
                lines = text::LineIndex::build(*file, pool, {}, plan).newlines();
                if (run > 0) took.push_back(base::elapsed_ms(begin));
            }
            std::ranges::sort(took);
            std::printf(
                "plan workers=%zu read=%s batch_kb=%zu lines=%zu median_ms=%.3f "
                "max_ms=%.3f\n",
                width, plan.copy ? "copy" : "map", plan.batch / 1024, lines, took[took.size() / 2],
                took.back());
        }
    }
    std::puts("benchmark complete");
    return {};
}

} // namespace velox::app
