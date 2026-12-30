// Domain: platform
// Windows のウィンドウ。Win32 を直接使い、文字の入力は TextService (TSF) に任せる。
#include <windows.h>
// windows.h の後に読むもの
#include "text_service.h"
#include "velox/base/log.h"
#include "velox/base/wide.h"
#include "velox/platform/window.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <utility>

namespace velox::platform {
namespace {

using Microsoft::WRL::ComPtr;
constexpr wchar_t kClass[] = L"VeloxWindow";
constexpr UINT kWake = WM_APP + 1;

bool down(int key) noexcept { return GetKeyState(key) < 0; }

Modifiers modifiers() noexcept {
    Modifiers now{.shift = down(VK_SHIFT), .control = down(VK_CONTROL), .alt = down(VK_MENU)};
    if (down(VK_RMENU) && down(VK_LCONTROL))
        now.control = now.alt = false; // AltGr は文字を打つためのキー
    return now;
}

Key key_of(WPARAM code) noexcept {
    const auto offset = [&](Key first, WPARAM base) {
        return static_cast<Key>(std::to_underlying(first) + (code - base));
    };
    if (code >= 'A' && code <= 'Z') return offset(Key::A, 'A');
    if (code >= '0' && code <= '9') return offset(Key::Digit0, '0');
    if (code >= VK_F1 && code <= VK_F12) return offset(Key::F1, VK_F1);
    switch (code) {
        case VK_UP: return Key::Up;
        case VK_DOWN: return Key::Down;
        case VK_LEFT: return Key::Left;
        case VK_RIGHT: return Key::Right;
        case VK_HOME: return Key::Home;
        case VK_END: return Key::End;
        case VK_PRIOR: return Key::PageUp;
        case VK_NEXT: return Key::PageDown;
        case VK_RETURN: return Key::Enter;
        case VK_TAB: return Key::Tab;
        case VK_BACK: return Key::Backspace;
        case VK_DELETE: return Key::Delete;
        case VK_ESCAPE: return Key::Escape;
        case VK_INSERT: return Key::Insert;
        case VK_NUMPAD0: return Key::Digit0;
        case VK_ADD:
        case VK_OEM_PLUS: return Key::Plus;
        case VK_SUBTRACT:
        case VK_OEM_MINUS: return Key::Minus;
        case VK_OEM_COMMA: return Key::Comma;
        case VK_OEM_PERIOD: return Key::Period;
        case VK_SPACE: return Key::Space;
        default: break;
    }
    // 記号のキーは配列によって仮想キーが違うので、そのキーで打てる文字から決める。
    switch (MapVirtualKeyW(static_cast<UINT>(code), MAPVK_VK_TO_CHAR) & 0x7FFF) {
        case '/': return Key::Slash;
        case '\\': return Key::Backslash;
        case '[': return Key::BracketLeft;
        case ']': return Key::BracketRight;
        case '`':
        case '@': return Key::Backquote;
        case ';': return Key::Semicolon;
        case '\'':
        case ':': return Key::Quote;
        default: return Key::None;
    }
}

LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam);

/// 開く、または保存する窓を出す。
std::optional<std::filesystem::path> ask(HWND owner, REFCLSID kind, FILEOPENDIALOGOPTIONS extra,
                                         const std::filesystem::path& suggestion) {
    ComPtr<IFileDialog> dialog;
    if (FAILED(CoCreateInstance(kind, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return std::nullopt;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | extra | FOS_FORCEFILESYSTEM);
    if (!suggestion.empty()) {
        dialog->SetFileName(suggestion.filename().c_str());
        ComPtr<IShellItem> folder;
        if (suggestion.has_parent_path() &&
            SUCCEEDED(SHCreateItemFromParsingName(suggestion.parent_path().c_str(), nullptr,
                                                  IID_PPV_ARGS(&folder))))
            dialog->SetFolder(folder.Get());
    }
    ComPtr<IShellItem> chosen;
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(&chosen))) return std::nullopt;
    wchar_t* path = nullptr;
    if (FAILED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path))) return std::nullopt;
    std::filesystem::path out(path);
    CoTaskMemFree(path);
    return out;
}

/// クリップボードを開いている間だけ生きる。ほかのアプリが使っていたら少し待つ。
class Clipboard {
public:
    explicit Clipboard(HWND window) noexcept {
        for (int i = 0; i < 10 && !open_; ++i) {
            open_ = OpenClipboard(window) != FALSE;
            if (!open_) Sleep(2);
        }
    }
    ~Clipboard() {
        if (open_) CloseClipboard();
    }
    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;
    explicit operator bool() const noexcept { return open_; }

private:
    bool open_ = false;
};

} // namespace

void show_failure(std::string_view message) {
    base::log_error(message);
    // 端末や計測の道具から起動したときは、標準エラーに書いたものが読める。
    if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_UNKNOWN)
        MessageBoxW(nullptr, base::widen(message).c_str(), L"Velox", MB_OK | MB_ICONERROR);
}

std::string_view to_string(WindowError /*error*/) noexcept { return "ウィンドウを作れません"; }

struct Window::Impl {
    HWND window = nullptr;
    std::unique_ptr<TextService> service;
    std::vector<Event> events;
    std::function<void(std::vector<Event>&)> modal;
    std::array<HCURSOR, 4> cursors{};
    Cursor cursor = Cursor::Arrow;
    wchar_t high_surrogate = 0;
    int clicks = 0;
    DWORD last_click = 0;
    POINT last_point{};
    WPARAM last_button = 0;
    bool in_modal = false;
    bool ole = false;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    ~Impl() {
        service.reset();
        if (window != nullptr) {
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            DestroyWindow(window);
        }
        if (ole) OleUninitialize();
    }

    template <typename T>
    void push(T what) {
        events.push_back({std::move(what), base::Clock::now()});
    }
    void push_character(wchar_t unit);
    void push_button(Button button, bool pressed, WPARAM which, LPARAM lparam);
    void run_modal() {
        if (!modal || events.empty()) return;
        auto taken = std::exchange(events, {});
        modal(taken);
    }
    LRESULT handle(UINT message, WPARAM wparam, LPARAM lparam);
};

namespace {

LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = std::bit_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA, std::bit_cast<LONG_PTR>(create->lpCreateParams));
        EnableNonClientDpiScaling(window);
    }
    auto* const impl = std::bit_cast<Window::Impl*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (impl == nullptr) return DefWindowProcW(window, message, wparam, lparam);
    impl->window = window;
    return impl->handle(message, wparam, lparam);
}

} // namespace

void Window::Impl::push_character(wchar_t unit) {
    if (unit >= 0xD800 && unit < 0xDC00) {
        high_surrogate = unit;
        return;
    }
    std::wstring text;
    if (unit >= 0xDC00 && unit < 0xE000 && high_surrogate != 0) text += high_surrogate;
    high_surrogate = 0;
    if (unit < 0x20 || unit == 0x7F) return; // 制御文字はキーの方で扱う
    text += unit;
    push(TextInput{base::narrow(text)});
}

void Window::Impl::push_button(Button button, bool pressed, WPARAM which, LPARAM lparam) {
    const POINT at{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if (pressed) {
        const DWORD now = static_cast<DWORD>(GetMessageTime());
        const bool again = which == last_button && now - last_click <= GetDoubleClickTime() &&
                           std::abs(at.x - last_point.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                           std::abs(at.y - last_point.y) <= GetSystemMetrics(SM_CYDOUBLECLK);
        clicks = again ? clicks + 1 : 1;
        last_click = now;
        last_point = at;
        last_button = which;
        SetCapture(window);
    } else {
        ReleaseCapture();
    }
    push(PointerButton{button, pressed, clicks, static_cast<float>(at.x), static_cast<float>(at.y),
                       modifiers()});
}

LRESULT Window::Impl::handle(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CLOSE: push(CloseRequest{}); return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (wparam == VK_PROCESSKEY || wparam == VK_PACKET) return 0;
            push(KeyPress{key_of(wparam), modifiers(), (lparam & (1 << 30)) != 0});
            // Alt+F4 と Alt+Space は OS に渡す。
            if (message == WM_SYSKEYDOWN && (wparam == VK_F4 || wparam == VK_SPACE)) break;
            return 0;
        case WM_KEYUP:
        case WM_SYSKEYUP: push(KeyRelease{key_of(wparam)}); return 0;
        case WM_CHAR: push_character(static_cast<wchar_t>(wparam)); return 0;
        case WM_SYSCHAR:
            if (wparam == VK_SPACE) break;
            return 0;
        case WM_MOUSEMOVE:
            push(PointerMove{static_cast<float>(GET_X_LPARAM(lparam)),
                             static_cast<float>(GET_Y_LPARAM(lparam)), modifiers()});
            return 0;
        case WM_LBUTTONDOWN: push_button(Button::Left, true, 0, lparam); return 0;
        case WM_LBUTTONUP: push_button(Button::Left, false, 0, lparam); return 0;
        case WM_MBUTTONDOWN: push_button(Button::Middle, true, 1, lparam); return 0;
        case WM_MBUTTONUP: push_button(Button::Middle, false, 1, lparam); return 0;
        case WM_RBUTTONDOWN: push_button(Button::Right, true, 2, lparam); return 0;
        case WM_RBUTTONUP: push_button(Button::Right, false, 2, lparam); return 0;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL: {
            const float turn = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
            push(message == WM_MOUSEWHEEL ? Wheel{0, turn, modifiers()}
                                          : Wheel{turn, 0, modifiers()});
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lparam) != HTCLIENT) break;
            SetCursor(cursors[std::to_underlying(cursor)]);
            return TRUE;
        case WM_ENTERSIZEMOVE: in_modal = true; return 0;
        case WM_EXITSIZEMOVE: in_modal = false; return 0;
        case WM_SIZE:
            push(Resize{});
            if (in_modal) run_modal();
            return 0;
        case WM_DPICHANGED: {
            const auto* place = std::bit_cast<const RECT*>(lparam);
            SetWindowPos(window, nullptr, place->left, place->top, place->right - place->left,
                         place->bottom - place->top, SWP_NOZORDER | SWP_NOACTIVATE);
            push(Resize{});
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(window, &paint);
            EndPaint(window, &paint);
            push(Resize{});
            if (in_modal) run_modal();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_SETFOCUS: push(FocusChange{true}); return 0;
        case WM_KILLFOCUS: push(FocusChange{false}); return 0;
        case WM_SETTINGCHANGE:
            if (lparam != 0 &&
                std::wcscmp(std::bit_cast<const wchar_t*>(lparam), L"ImmersiveColorSet") == 0)
                push(ThemeChange{});
            break;
        case WM_DROPFILES: {
            const auto drop = std::bit_cast<HDROP>(wparam);
            FileDrop files;
            for (UINT i = 0, count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0); i < count; ++i) {
                std::wstring path(DragQueryFileW(drop, i, nullptr, 0), L'\0');
                DragQueryFileW(drop, i, path.data(), static_cast<UINT>(path.size()) + 1);
                files.paths.emplace_back(std::move(path));
            }
            DragFinish(drop);
            push(std::move(files));
            return 0;
        }
        case kWake: push(Wake{}); return 0;
        default: break;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

Window::Window(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Window::~Window() = default;
Window::Window(Window&&) noexcept = default;
Window& Window::operator=(Window&&) noexcept = default;

std::expected<Window, WindowError> Window::create(std::string_view title, int width, int height) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto impl = std::make_unique<Impl>();
    impl->ole = SUCCEEDED(OleInitialize(nullptr));
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW kind{};
    kind.cbSize = sizeof(kind);
    kind.lpfnWndProc = window_procedure;
    kind.hInstance = instance;
    kind.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    kind.lpszClassName = kClass;
    RegisterClassExW(&kind); // 2 つ目のウィンドウでは登録済み
    const std::wstring name = base::widen(title);
    const UINT dpi = GetDpiForSystem();
    const auto scaled = [&](int value) {
        return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    };
    impl->window =
        CreateWindowExW(WS_EX_ACCEPTFILES, kClass, name.c_str(),
                        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                        scaled(width), scaled(height), nullptr, nullptr, instance, impl.get());
    if (impl->window == nullptr) return std::unexpected(WindowError::Unavailable);
    impl->cursors = {LoadCursorW(nullptr, IDC_ARROW), LoadCursorW(nullptr, IDC_IBEAM),
                     LoadCursorW(nullptr, IDC_SIZEWE), LoadCursorW(nullptr, IDC_HAND)};
    impl->service = TextService::create(
        impl->window,
        {.commit = [raw = impl.get()](std::string text) { raw->push(TextInput{std::move(text)}); },
         .compose =
             [raw = impl.get()](Composition composition) { raw->push(std::move(composition)); }});
    impl->events.clear();
    return Window(std::move(impl));
}

void Window::poll(std::vector<Event>& out, bool wait, int timeout_ms) {
    if (wait && impl_->events.empty())
        MsgWaitForMultipleObjectsEx(0, nullptr,
                                    timeout_ms < 0 ? INFINITE : static_cast<DWORD>(timeout_ms),
                                    QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
        if (message.message == WM_QUIT) {
            impl_->push(CloseRequest{});
            break;
        }
        if (impl_->service && impl_->service->consumes(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    std::ranges::move(impl_->events, std::back_inserter(out));
    impl_->events.clear();
}

std::function<void()> Window::waker() const {
    return [window = impl_->window] { PostMessageW(window, kWake, 0, 0); };
}

NativeWindow Window::native() const noexcept {
    return {.type = NativeWindow::Type::Win32,
            .display = GetModuleHandleW(nullptr),
            .window = impl_->window};
}

std::pair<std::uint32_t, std::uint32_t> Window::pixel_size() const noexcept {
    RECT client{};
    if (IsIconic(impl_->window) != FALSE || GetClientRect(impl_->window, &client) == FALSE)
        return {0, 0};
    return {static_cast<std::uint32_t>(client.right), static_cast<std::uint32_t>(client.bottom)};
}

float Window::scale() const noexcept {
    return static_cast<float>(GetDpiForWindow(impl_->window)) /
           static_cast<float>(USER_DEFAULT_SCREEN_DPI);
}

bool Window::dark_mode() const noexcept {
    DWORD light = 1;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}

void Window::set_dark_frame(bool dark) {
    const BOOL value = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(impl_->window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &value,
                          sizeof(value));
}
void Window::set_modal_handler(std::function<void(std::vector<Event>&)> handler) {
    impl_->modal = std::move(handler);
}
void Window::show() {
    ShowWindow(impl_->window, SW_SHOWNORMAL);
    SetForegroundWindow(impl_->window);
}
bool Window::show_pixels(std::span<const std::uint32_t> pixels, std::uint32_t width,
                         std::uint32_t height) {
    if (pixels.empty()) return true;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = static_cast<LONG>(width);
    info.bmiHeader.biHeight = -static_cast<LONG>(height); // 上の行から
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    const HDC screen = GetDC(impl_->window);
    if (screen == nullptr) return false;
    const int lines = SetDIBitsToDevice(screen, 0, 0, width, height, 0, 0, 0, height, pixels.data(),
                                        &info, DIB_RGB_COLORS);
    ReleaseDC(impl_->window, screen);
    return lines != 0;
}
void Window::answer() {
    MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_SENDMESSAGE, 0);
    MSG ignored{};
    PeekMessageW(&ignored, nullptr, 0, 0, PM_NOREMOVE | (QS_SENDMESSAGE << 16));
}
void Window::raise() {
    if (IsIconic(impl_->window)) ShowWindow(impl_->window, SW_RESTORE);
    SetForegroundWindow(impl_->window);
}
void Window::set_title(std::string_view title) {
    SetWindowTextW(impl_->window, base::widen(title).c_str());
}
void Window::set_cursor(Cursor cursor) {
    if (std::exchange(impl_->cursor, cursor) != cursor)
        SetCursor(impl_->cursors[std::to_underlying(cursor)]);
}
void Window::set_text_area(std::optional<TextArea> area) {
    if (impl_->service) impl_->service->set_area(area);
}
void Window::finish_composition(std::vector<Event>& out) {
    if (!impl_->service) return;
    auto waiting = std::exchange(impl_->events, {});
    impl_->service->finish();
    std::ranges::move(impl_->events, std::back_inserter(out));
    impl_->events = std::move(waiting);
}

std::string Window::clipboard() const {
    const Clipboard opened(impl_->window);
    if (!opened) return {};
    const HANDLE data = GetClipboardData(CF_UNICODETEXT);
    const auto* text = data != nullptr ? static_cast<const wchar_t*>(GlobalLock(data)) : nullptr;
    if (text == nullptr) return {};
    std::string out = base::narrow({text, wcsnlen(text, GlobalSize(data) / sizeof(wchar_t))});
    GlobalUnlock(data);
    return out;
}

void Window::set_clipboard(std::string_view utf8) {
    const std::wstring text = base::widen(utf8);
    const Clipboard opened(impl_->window);
    if (!opened) return;
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory == nullptr) return;
    if (void* const at = GlobalLock(memory); at != nullptr) {
        std::memcpy(at, text.c_str(), bytes);
        GlobalUnlock(memory);
        if (SetClipboardData(CF_UNICODETEXT, memory) != nullptr) return; // 渡したあとは OS が持ち主
    }
    GlobalFree(memory);
}

std::optional<std::filesystem::path> Window::ask_open() {
    return ask(impl_->window, CLSID_FileOpenDialog, FOS_FILEMUSTEXIST, {});
}
std::optional<std::filesystem::path> Window::ask_open_folder() {
    return ask(impl_->window, CLSID_FileOpenDialog, FOS_PICKFOLDERS, {});
}
std::optional<std::filesystem::path> Window::ask_save(const std::filesystem::path& suggestion) {
    return ask(impl_->window, CLSID_FileSaveDialog, FOS_OVERWRITEPROMPT, suggestion);
}

} // namespace velox::platform
