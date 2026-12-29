// Domain: platform
// Linux (と macOS) のウィンドウ。SDL3 の IME、クリップボード、ファイル選択を使う。
#include "velox/base/log.h"
#include "velox/base/unicode.h"
#include "velox/base/wide.h"
#include "velox/platform/window.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <span>
#include <utility>

namespace velox::platform {
namespace {

Modifiers modifiers_of(SDL_Keymod state) noexcept {
    return {.shift = (state & SDL_KMOD_SHIFT) != 0,
            .control = (state & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0,
            .alt = (state & SDL_KMOD_ALT) != 0};
}

Key key_of(SDL_Keycode code) noexcept {
    const auto offset = [](Key first, SDL_Keycode value, SDL_Keycode base) {
        return static_cast<Key>(std::to_underlying(first) + (value - base));
    };
    if (code >= SDLK_A && code <= SDLK_Z) return offset(Key::A, code, SDLK_A);
    if (code >= SDLK_0 && code <= SDLK_9) return offset(Key::Digit0, code, SDLK_0);
    if (code >= SDLK_F1 && code <= SDLK_F12) return offset(Key::F1, code, SDLK_F1);
    switch (code) {
        case SDLK_UP: return Key::Up;
        case SDLK_DOWN: return Key::Down;
        case SDLK_LEFT: return Key::Left;
        case SDLK_RIGHT: return Key::Right;
        case SDLK_HOME: return Key::Home;
        case SDLK_END: return Key::End;
        case SDLK_PAGEUP: return Key::PageUp;
        case SDLK_PAGEDOWN: return Key::PageDown;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return Key::Enter;
        case SDLK_TAB: return Key::Tab;
        case SDLK_BACKSPACE: return Key::Backspace;
        case SDLK_DELETE: return Key::Delete;
        case SDLK_ESCAPE: return Key::Escape;
        case SDLK_INSERT: return Key::Insert;
        case SDLK_PLUS:
        case SDLK_EQUALS:
        case SDLK_KP_PLUS: return Key::Plus;
        case SDLK_MINUS:
        case SDLK_KP_MINUS: return Key::Minus;
        case SDLK_KP_0: return Key::Digit0;
        case SDLK_COMMA: return Key::Comma;
        case SDLK_PERIOD: return Key::Period;
        case SDLK_SLASH: return Key::Slash;
        case SDLK_BACKSLASH: return Key::Backslash;
        case SDLK_LEFTBRACKET: return Key::BracketLeft;
        case SDLK_RIGHTBRACKET: return Key::BracketRight;
        case SDLK_GRAVE: return Key::Backquote;
        case SDLK_SEMICOLON: return Key::Semicolon;
        case SDLK_APOSTROPHE: return Key::Quote;
        case SDLK_SPACE: return Key::Space;
        default: return Key::None;
    }
}

/// 文字数で数えた位置をバイト位置に直す。
std::size_t byte_offset(std::string_view utf8, int characters) noexcept {
    std::size_t at = 0;
    for (int i = 0; i < characters && at < utf8.size(); ++i)
        at += base::decode_utf8(utf8.substr(at)).length;
    return at;
}

struct Answered {
    std::atomic<bool> done = false;
    std::optional<std::filesystem::path> path;
};

void SDLCALL on_chosen(void* user, const char* const* files, int /*filter*/) {
    auto* answered = static_cast<Answered*>(user);
    if (files != nullptr && *files != nullptr) answered->path = base::path_from_utf8(*files);
    answered->done.store(true);
}

} // namespace

void show_failure(std::string_view message) { base::log_error(message); }

std::string_view to_string(WindowError /*error*/) noexcept { return "ウィンドウを作れません"; }

struct Window::Impl {
    SDL_Window* window = nullptr;
    Uint32 wake_event = 0;
    std::array<SDL_Cursor*, 4> cursors{};
    std::vector<std::filesystem::path> dropped;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    ~Impl() {
        for (auto* cursor : cursors) SDL_DestroyCursor(cursor);
        SDL_DestroyWindow(window);
        SDL_Quit();
    }

    void translate(const SDL_Event& event, std::vector<Event>& out);
    std::optional<std::filesystem::path> wait_for(Answered& answered) {
        while (!answered.done.load()) {
            SDL_PumpEvents();
            SDL_Delay(5);
        }
        return answered.path;
    }
};

void Window::Impl::translate(const SDL_Event& event, std::vector<Event>& out) {
    const float density = SDL_GetWindowPixelDensity(window);
    // SDL の時刻 (ns) は OS が受け取った時刻なので、待ち行列に居た時間も含めて測れる。
    const auto age = std::chrono::nanoseconds(SDL_GetTicksNS() - event.common.timestamp);
    const auto at = base::Clock::now() - std::chrono::duration_cast<base::Clock::duration>(age);
    const auto push = [&](auto what) { out.push_back({std::move(what), at}); };
    switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: push(CloseRequest{}); break;
        case SDL_EVENT_KEY_DOWN:
            push(KeyPress{key_of(event.key.key), modifiers_of(event.key.mod), event.key.repeat});
            break;
        case SDL_EVENT_KEY_UP: push(KeyRelease{key_of(event.key.key)}); break;
        case SDL_EVENT_TEXT_INPUT: push(TextInput{event.text.text}); break;
        case SDL_EVENT_TEXT_EDITING: {
            Composition composition;
            composition.text = event.edit.text;
            const std::size_t begin = byte_offset(composition.text, event.edit.start);
            const std::size_t end =
                byte_offset(composition.text, event.edit.start + std::max(event.edit.length, 0));
            composition.caret = end;
            composition.clauses.push_back({0, composition.text.size(), false});
            if (end > begin) composition.clauses.push_back({begin, end, true});
            push(std::move(composition));
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            push(PointerMove{event.motion.x * density, event.motion.y * density,
                             modifiers_of(SDL_GetModState())});
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const auto button = event.button.button == SDL_BUTTON_LEFT     ? Button::Left
                                : event.button.button == SDL_BUTTON_MIDDLE ? Button::Middle
                                                                           : Button::Right;
            push(PointerButton{button, event.button.down, event.button.clicks,
                               event.button.x * density, event.button.y * density,
                               modifiers_of(SDL_GetModState())});
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            push(Wheel{event.wheel.x, event.wheel.y, modifiers_of(SDL_GetModState())});
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        case SDL_EVENT_WINDOW_EXPOSED:
        case SDL_EVENT_WINDOW_RESTORED: push(Resize{}); break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED: push(FocusChange{true}); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: push(FocusChange{false}); break;
        case SDL_EVENT_SYSTEM_THEME_CHANGED: push(ThemeChange{}); break;
        case SDL_EVENT_DROP_FILE: dropped.push_back(base::path_from_utf8(event.drop.data)); break;
        case SDL_EVENT_DROP_COMPLETE:
            if (!dropped.empty()) push(FileDrop{std::exchange(dropped, {})});
            break;
        default:
            if (event.type == wake_event) push(Wake{});
            break;
    }
}

Window::Window(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Window::~Window() = default;
Window::Window(Window&&) noexcept = default;
Window& Window::operator=(Window&&) noexcept = default;

std::expected<Window, WindowError> Window::create(std::string_view title, int width, int height) {
    // IME の変換中の文字は Velox が本文の中に描く。
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0"); // CPU で描いた画面は、そのまま出す
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        base::log_error(std::string("SDL: ") + SDL_GetError());
        return std::unexpected(WindowError::Unavailable);
    }
    auto impl = std::make_unique<Impl>();
    const std::string name(title);
    impl->window =
        SDL_CreateWindow(name.c_str(), width, height,
                         SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (impl->window == nullptr) {
        base::log_error(std::string("SDL: ") + SDL_GetError());
        return std::unexpected(WindowError::Unavailable);
    }
    impl->wake_event = SDL_RegisterEvents(1);
    impl->cursors = {SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT),
                     SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT),
                     SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE),
                     SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER)};
    return Window(std::move(impl));
}

void Window::poll(std::vector<Event>& out, bool wait, int timeout_ms) {
    SDL_Event event{};
    if (wait && (timeout_ms < 0 ? SDL_WaitEvent(&event) : SDL_WaitEventTimeout(&event, timeout_ms)))
        impl_->translate(event, out);
    while (SDL_PollEvent(&event)) impl_->translate(event, out);
}

std::function<void()> Window::waker() const {
    return [type = impl_->wake_event] {
        SDL_Event event{};
        event.type = type;
        event.common.timestamp = SDL_GetTicksNS();
        SDL_PushEvent(&event);
    };
}

NativeWindow Window::native() const noexcept {
    const SDL_PropertiesID properties = SDL_GetWindowProperties(impl_->window);
    const std::string_view driver = SDL_GetCurrentVideoDriver();
    NativeWindow native;
    if (driver == "wayland") {
        native.type = NativeWindow::Type::Wayland;
        native.display =
            SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
        native.window =
            SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
    } else {
        native.type = NativeWindow::Type::Xlib;
        native.display =
            SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
        native.xid = static_cast<std::uint64_t>(
            SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    }
    return native;
}

std::pair<std::uint32_t, std::uint32_t> Window::pixel_size() const noexcept {
    int width = 0;
    int height = 0;
    if ((SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) != 0) return {0, 0};
    SDL_GetWindowSizeInPixels(impl_->window, &width, &height);
    return {static_cast<std::uint32_t>(std::max(width, 0)),
            static_cast<std::uint32_t>(std::max(height, 0))};
}

float Window::scale() const noexcept {
    const float scale = SDL_GetWindowDisplayScale(impl_->window);
    return scale > 0 ? scale : 1;
}

bool Window::dark_mode() const noexcept { return SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK; }
void Window::set_dark_frame(bool /*dark*/) {}
void Window::set_modal_handler(std::function<void(std::vector<Event>&)> /*handler*/) {}
void Window::show() { SDL_ShowWindow(impl_->window); }
bool Window::show_pixels(std::span<const std::uint32_t> pixels, std::uint32_t width,
                         std::uint32_t height) {
    if (pixels.empty()) {
        SDL_DestroyWindowSurface(impl_->window);
        return true;
    }
    // Wayland では、CPU の画面を出したウィンドウを Vulkan に渡し直せない。
    if (std::string_view(SDL_GetCurrentVideoDriver()) != "x11") return false;
    SDL_Surface* const target = SDL_GetWindowSurface(impl_->window);
    if (target == nullptr || target->w != static_cast<int>(width) ||
        target->h != static_cast<int>(height))
        return false;
    const std::span out(static_cast<std::byte*>(target->pixels),
                        static_cast<std::size_t>(target->pitch) * height);
    if (!SDL_ConvertPixels(static_cast<int>(width), static_cast<int>(height),
                           SDL_PIXELFORMAT_XRGB8888, pixels.data(), static_cast<int>(width * 4),
                           target->format, out.data(), target->pitch))
        return false;
    return SDL_UpdateWindowSurface(impl_->window);
}
void Window::answer() { SDL_Delay(1); }
void Window::raise() {
    SDL_RestoreWindow(impl_->window);
    SDL_RaiseWindow(impl_->window);
}
void Window::set_title(std::string_view title) {
    SDL_SetWindowTitle(impl_->window, std::string(title).c_str());
}
void Window::set_cursor(Cursor cursor) {
    SDL_SetCursor(impl_->cursors[std::to_underlying(cursor)]);
}

void Window::set_text_area(std::optional<TextArea> area) {
    if (!area) {
        SDL_StopTextInput(impl_->window);
        return;
    }
    const float density = SDL_GetWindowPixelDensity(impl_->window);
    const SDL_Rect rect{static_cast<int>(area->x / density), static_cast<int>(area->y / density),
                        static_cast<int>(std::ceil(area->width / density)),
                        static_cast<int>(std::ceil(area->height / density))};
    SDL_SetTextInputArea(impl_->window, &rect, 0);
    if (!SDL_TextInputActive(impl_->window)) SDL_StartTextInput(impl_->window);
}

void Window::finish_composition(std::vector<Event>& out) {
    SDL_ClearComposition(impl_->window);
    out.push_back({Composition{}, base::Clock::now()});
}

std::string Window::clipboard() const {
    char* const text = SDL_GetClipboardText();
    std::string out = text != nullptr ? text : "";
    SDL_free(text);
    return out;
}

void Window::set_clipboard(std::string_view utf8) {
    SDL_SetClipboardText(std::string(utf8).c_str());
}

std::optional<std::filesystem::path> Window::ask_open() {
    Answered answered;
    SDL_ShowOpenFileDialog(on_chosen, &answered, impl_->window, nullptr, 0, nullptr, false);
    return impl_->wait_for(answered);
}

std::optional<std::filesystem::path> Window::ask_open_folder() {
    Answered answered;
    SDL_ShowOpenFolderDialog(on_chosen, &answered, impl_->window, nullptr, false);
    return impl_->wait_for(answered);
}

std::optional<std::filesystem::path> Window::ask_save(const std::filesystem::path& suggestion) {
    Answered answered;
    const std::string initial = base::path_to_utf8(suggestion);
    SDL_ShowSaveFileDialog(on_chosen, &answered, impl_->window, nullptr, 0,
                           initial.empty() ? nullptr : initial.c_str());
    return impl_->wait_for(answered);
}

} // namespace velox::platform
