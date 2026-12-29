// Domain: application
#include "app.h"

#include "velox/base/marks.h"
#include "velox/base/wide.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace velox::app {
namespace {

using namespace std::chrono_literals;
constexpr auto kBlink = 530ms;
constexpr auto kDiskInterval = 1s;

render::Surface surface_of(platform::Window& window) {
    const auto native = window.native();
    render::Surface surface;
    switch (native.type) {
        case platform::NativeWindow::Type::Win32:
            surface.type = render::Surface::Type::Win32;
            break;
        case platform::NativeWindow::Type::Xlib: surface.type = render::Surface::Type::Xlib; break;
        case platform::NativeWindow::Type::Wayland:
            surface.type = render::Surface::Type::Wayland;
            break;
    }
    surface.display = native.display;
    surface.window = native.window;
    surface.xid = native.xid;
    surface.size = [&window] { return window.pixel_size(); };
    surface.show_pixels = [&window](std::span<const std::uint32_t> pixels, std::uint32_t width,
                                    std::uint32_t height) {
        return window.show_pixels(pixels, width, height);
    };
    return surface;
}

} // namespace

App::App(const Options& options, platform::Window window)
    : window_(std::move(window)),
      mailbox_(window_.waker()),
      appearance_(options.settings),
      preview_(services_, {.open = [this](const std::string& target) { open_link(target); },
                           .failed =
                               [this](std::string reason) {
                                   show_notice(ui::Tone::Warning, std::move(reason));
                               },
                           .scrolled = [this] { dirty_ = true; }}),
      assistant_(services_, options.settings.parent_path() / "ai.state"),
      voice_(
          services_, options.settings.parent_path() / "voice.state",
          {.phrase = [this](const std::string& said) { on_phrase(said); },
           .order = [this](const std::string& said) { run_order(voice::parse_order(said, true)); },
           .failed =
               [this](const std::string& reason) { show_notice(ui::Tone::Warning, reason); }}),
      validation_(options.validation),
      vsync_(options.vsync) {}
App::~App() {
    // GPU の用意がウィンドウに問い合わせていることがあるので、答えながら終わりを待つ。
    while (renderer_ && renderer_->stage() == render::Renderer::Stage::Starting) window_.answer();
}

std::expected<std::unique_ptr<App>, std::string> App::create(const Options& options) {
    auto window = platform::Window::create("Velox", options.width, options.height);
    if (!window) return std::unexpected(std::string(platform::to_string(window.error())));
    base::mark("window");
    std::unique_ptr<App> app(
        new App(options,
                // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): 非公開のコンストラクター (§C2.2)
                std::move(*window)));
    const auto problems = app->appearance_.load();
    app->appearance_.set_scale(app->window_.scale());
    app->appearance_.set_system_dark(app->window_.dark_mode());
    app->set_up_menu();
    base::mark("settings");
    const auto settled = [raw = app.get()] {
        raw->mailbox_.post([raw] {
            if (raw->renderer_->stage() == render::Renderer::Stage::Failed)
                raw->show_notice(ui::Tone::Warning,
                                 "Vulkan を使えないので、CPU で描いています。動きが遅くなります");
        });
    };
    auto renderer = render::Renderer::create(
        surface_of(app->window_), app->pool_,
        {.vsync = options.vsync, .validation = options.validation, .settled = settled});
    if (!renderer) return std::unexpected(std::string(render::to_string(renderer.error())));
    app->renderer_.emplace(std::move(*renderer));
    app->apply_settings();
    base::mark("fonts");
    app->project_.listed = [raw = app.get()] { raw->symbols_.update(raw->project_.files()); };
    if (app->appearance_.fonts().empty())
        return std::unexpected(std::string("使えるフォントが見つかりません"));
    app->window_.set_modal_handler([raw = app.get()](std::vector<platform::Event>& events) {
        for (const auto& event : events) raw->handle(event);
        static_cast<void>(raw->draw());
    });
    if (options.mode == Mode::BenchOpen || options.mode == Mode::BenchKeys) return app;
    const bool opens = options.mode == Mode::Edit; // 起動の計測では、ファイルを後から開く
    if (opens)
        for (const auto& path : options.files) app->open(path);
    if (app->files_.empty())
        app->add(session::FileSession::untitled(app->services_, ++app->untitled_));
    else
        app->activate(0);
    if (options.line > 0) app->go_to(std::to_string(options.line), true);
    if (!problems.empty()) app->show_notice(ui::Tone::Warning, "設定: " + problems.front());
    return app;
}

void App::apply_settings() {
    if (appearance_.load_fonts()) renderer_->set_fonts(appearance_.fonts());
    window_.set_dark_frame(appearance_.dark());
    std::vector<std::string> extensions;
    for (const auto& language : appearance_.settings().languages)
        if (syntax::Grammar::known(language.name))
            extensions.insert(extensions.end(), language.extensions.begin(),
                              language.extensions.end());
    symbols_.set_extensions(std::move(extensions));
    servers_.configure(appearance_.settings().languages);
    assistant_.configure(appearance_.settings().ai);
    voice_.configure(appearance_.settings().voice);
    preview_.set_languages(
        std::make_shared<const std::vector<settings::Language>>(appearance_.settings().languages));
    dirty_ = true;
}

void App::reload_settings() {
    const auto problems = appearance_.load();
    apply_settings();
    if (problems.empty())
        notice_.reset();
    else
        show_notice(ui::Tone::Warning, "設定: " + problems.front());
}

void App::show_notice(ui::Tone tone, std::string text, std::vector<ui::Notice::Button> buttons) {
    if (buttons.empty())
        buttons.push_back(
            {"閉じる", [this] { deferred_.emplace_back([this] { notice_.reset(); }); }});
    notice_brief_ = false;
    notice_ = ui::Notice{.tone = tone, .text = std::move(text), .buttons = std::move(buttons)};
    dirty_ = true;
}

void App::serve(std::unique_ptr<platform::RequestListener> requests) {
    requests_ = std::move(requests);
    requests_->start([this](const platform::OpenRequest& request) {
        mailbox_.post([this, request] {
            window_.raise();
            for (const auto& path : request.files) open(path);
            if (!request.files.empty() && request.line > 0)
                go_to(std::to_string(request.line), true);
        });
    });
}

void App::update_title() {
    std::string title = (file().modified() ? "● " : "") + file().name() + " - Velox";
    if (title == title_) return;
    title_ = std::move(title);
    window_.set_title(title_);
}

void App::watch_disk(base::Time now) {
    if (!focused_ || now - disk_checked_ < kDiskInterval) return;
    disk_checked_ = now;
    for (const auto& file : files_)
        file->check_disk([this, weak = std::weak_ptr(file)](session::FileSession::Disk disk) {
            if (const auto changed = weak.lock()) disk_changed(changed, disk);
        });
    if (std::exchange(checking_settings_, true)) return;
    pool_.submit(base::Priority::Low,
                 [this, path = appearance_.file(), known = appearance_.stamp()] {
                     mailbox_.post([this, known, stamp = session::stamp_of(path)] {
                         checking_settings_ = false;
                         if (stamp != known && appearance_.stamp() == known) reload_settings();
                     });
                 });
}

void App::handle(const platform::Event& event) {
    const auto input = [&] {
        if (!input_at_) input_at_ = event.at;
        dirty_ = true;
        refresh_panel();
    };
    if (const auto* press = std::get_if<platform::KeyPress>(&event.what)) {
        input();
        on_key(*press);
    } else if (const auto* release = std::get_if<platform::KeyRelease>(&event.what)) {
        on_voice_release(release->key);
    } else if (const auto* text = std::get_if<platform::TextInput>(&event.what)) {
        input();
        on_text(text->utf8);
    } else if (const auto* composition = std::get_if<platform::Composition>(&event.what)) {
        input();
        on_composition(*composition);
    } else if (const auto* move = std::get_if<platform::PointerMove>(&event.what)) {
        on_move(*move);
    } else if (const auto* button = std::get_if<platform::PointerButton>(&event.what)) {
        input();
        on_pointer(*button);
    } else if (const auto* wheel = std::get_if<platform::Wheel>(&event.what)) {
        input();
        on_wheel(*wheel);
    } else if (std::holds_alternative<platform::Resize>(event.what)) {
        renderer_->resized();
        appearance_.set_scale(window_.scale());
        dirty_ = true;
    } else if (const auto* focus = std::get_if<platform::FocusChange>(&event.what)) {
        focused_ = focus->focused;
        if (!focused_) voice_.stop(); // ほかのアプリで話したことを聞かない
        disk_checked_ = {}; // 戻ってきたら、外での変更をすぐに確かめる
        if (focused_) project_.refresh();
        dirty_ = true;
    } else if (std::holds_alternative<platform::ThemeChange>(event.what)) {
        appearance_.set_system_dark(window_.dark_mode());
        window_.set_dark_frame(appearance_.dark());
        dirty_ = true;
    } else if (const auto* drop = std::get_if<platform::FileDrop>(&event.what)) {
        for (const auto& path : drop->paths) open(path);
    } else if (std::holds_alternative<platform::CloseRequest>(event.what)) {
        request_quit();
    }
    for (auto& action : std::exchange(deferred_, {})) action();
}

void App::step(bool wait) {
    const auto now = base::Clock::now();
    int timeout = 0;
    if (wait && !dirty_) {
        // 次に何かが変わる時刻まで待つ。カーソルの点滅、外での変更の確認、範囲を選んでいる間の自動スクロール。
        auto until =
            focused_ ? std::min(blink_from_ + kBlink, disk_checked_ + kDiskInterval) : now + 1h;
        if (const auto due = preview_.due()) until = std::min(until, *due);
        if (const auto due = servers_.due()) until = std::min(until, *due);
        if (completion_due_) until = std::min(until, *completion_due_);
        if (drag_ == Drag::Text) until = std::min(until, now + 30ms);
        timeout = static_cast<int>(std::clamp<std::int64_t>(
            std::chrono::ceil<std::chrono::milliseconds>(until - now).count(), 0, 3'600'000));
    }
    std::vector<platform::Event> events;
    window_.poll(events, wait && !dirty_ && timeout > 0, timeout);
    if (mailbox_.drain() > 0) dirty_ = true;
    for (const auto& event : events) handle(event);
    const auto after = base::Clock::now();
    if (drag_ == Drag::Text && events.empty()) drag_to(drag_x_, drag_y_);
    if (focused_ && after - blink_from_ >= kBlink) {
        blink_from_ = after;
        caret_shown_ = !caret_shown_;
        dirty_ = true;
    }
    watch_disk(after);
    update_completion(after);
    servers_.follow(after, project_.root(), files_[active_], appearance_.language(file()));
    preview_.update(after);
}

std::expected<void, std::string> App::wait_for_gpu() {
    using Stage = render::Renderer::Stage;
    while (renderer_->stage() != Stage::Gpu) {
        if (renderer_->stage() == Stage::Failed)
            return std::unexpected(std::string("Vulkan を使えません"));
        if (renderer_->stage() == Stage::Cpu)
            if (const auto drawn = draw(); !drawn) return std::unexpected(drawn.error());
        step(false);
        window_.answer();
    }
    return {};
}

std::expected<void, std::string> App::run() {
    window_.show();
    while (!quit_) {
        if (dirty_)
            if (const auto drawn = draw(); !drawn) return std::unexpected(drawn.error());
        step(true);
    }
    return {};
}

ui::Extent App::extent() const {
    const auto look = appearance_.look();
    const auto [width, height] = window_.pixel_size();
    return {.width = static_cast<float>(width) / look.scale,
            .height = static_cast<float>(height) / look.scale,
            .cell = look.font.advance * look.font_size,
            .line = std::round(look.font_size * 1.5F),
            .border = look.theme->panel_border};
}

} // namespace velox::app
