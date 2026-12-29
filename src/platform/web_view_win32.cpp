// Domain: platform
// WebView2 で Web の画面を置く。用意は非同期で、WebView2 が UI スレッドで呼び戻す。
#include "velox/base/wide.h"
#include "velox/platform/web_view.h"

// clang-format off: WebView2.h は、windows.h と objbase.h の後に置く
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <WebView2.h>
#include <wrl/client.h>
// clang-format on

#include <algorithm>
#include <cmath>
#include <utility>

namespace velox::platform {
namespace {

using Microsoft::WRL::ComPtr;

/// WebView2 の呼び戻しの口。どれも引数が 2 つなので、1 つの型で足りる。
template <class Interface, class First, class Second>
class Handler final : public Interface {
public:
    using Call = std::function<void(First, Second)>;
    explicit Handler(Call call) : call_(std::move(call)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (out == nullptr) return E_POINTER;
        if (id != __uuidof(IUnknown) && id != __uuidof(Interface)) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++count_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --count_;
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): COM の参照の数で寿命を決める (§C2.2)
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE Invoke(First first, Second second) override {
        call_(first, second);
        return S_OK;
    }

private:
    ~Handler() = default;
    Call call_;
    ULONG count_ = 1; // UI スレッドだけで増減する
};

template <class Interface, class First, class Second>
ComPtr<Interface> handler(std::function<void(First, Second)> call) {
    ComPtr<Interface> out;
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): COM の参照の数で寿命を決める (§C2.2)
    out.Attach(new Handler<Interface, First, Second>(std::move(call)));
    return out;
}

std::filesystem::path data_folder() {
    return base::environment_path("LOCALAPPDATA").value_or(std::filesystem::temp_directory_path()) /
           "Velox" / "WebView2";
}

/// WebView2 が確保した文字列を受け取り、返す。
std::string take(LPWSTR text) {
    if (text == nullptr) return {};
    std::string out = base::narrow(text);
    CoTaskMemFree(text);
    return out;
}

bool run(const std::wstring& what) {
    const HINSTANCE result =
        ShellExecuteW(nullptr, L"open", what.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): 32 より大きければ成功 (§C2.5)
    return reinterpret_cast<INT_PTR>(result) > 32;
}

} // namespace

bool open_external(std::string_view url) {
    const bool safe =
        url.starts_with("https://") || url.starts_with("http://") || url.starts_with("mailto:");
    return safe && run(base::widen(url));
}

bool open_page(const std::filesystem::path& file) { return run(file.wstring()); }

struct WebView::Impl {
    HWND window = nullptr;
    std::string html;
    Events events;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    TextArea area;
    bool visible = false;
    bool ready = false;
    std::filesystem::path folder;

    void fail(HRESULT code) const {
        if (code == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
            events.failed("プレビューには Microsoft Edge WebView2 ランタイムが要ります");
        else
            events.failed("プレビューを用意できません (" +
                          std::to_string(static_cast<unsigned long>(code)) + ")");
    }
    void place() const {
        if (!controller) return;
        const RECT bounds{static_cast<LONG>(std::lround(area.x)),
                          static_cast<LONG>(std::lround(area.y)),
                          static_cast<LONG>(std::lround(area.x + area.width)),
                          static_cast<LONG>(std::lround(area.y + area.height))};
        controller->put_Bounds(bounds);
        controller->put_IsVisible(visible ? TRUE : FALSE);
    }
    void map() const {
        ComPtr<ICoreWebView2_3> mapped;
        if (folder.empty() || !view || FAILED(view.As(&mapped))) return;
        mapped->SetVirtualHostNameToFolderMapping(base::widen(kHost).c_str(), folder.c_str(),
                                                  COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
    }
    /// 文字を見せるだけのページなので、使わない働きを止める。
    void restrict() const {
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(view->get_Settings(&settings))) return;
        settings->put_AreDefaultScriptDialogsEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
    }
};

bool WebView::available() noexcept { return true; }

WebView::WebView(const Window& window, std::string html, Events events)
    : impl_(std::make_shared<Impl>()) {
    impl_->window = static_cast<HWND>(window.native().window);
    impl_->html = std::move(html);
    impl_->events = std::move(events);
    const std::weak_ptr<Impl> weak = impl_;

    const auto on_ready = [weak](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) {
        const auto impl = weak.lock();
        if (!impl || std::exchange(impl->ready, true)) return;
        impl->events.ready();
    };
    const auto on_message = [weak](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) {
        const auto impl = weak.lock();
        LPWSTR text = nullptr;
        if (impl && SUCCEEDED(args->TryGetWebMessageAsString(&text)))
            impl->events.message(take(text));
    };
    // 初めに渡したページのほかへは移らない。リンクはページの中の仕組みが知らせてくる。
    const auto on_navigate = [weak](ICoreWebView2*,
                                    ICoreWebView2NavigationStartingEventArgs* args) {
        if (const auto impl = weak.lock(); !impl || impl->ready) args->put_Cancel(TRUE);
    };
    const auto on_window = [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
        args->put_Handled(TRUE);
    };
    // Web の画面に焦点があっても、エディタのショートカットを使えるようにする。
    const auto on_key = [weak](ICoreWebView2Controller*,
                               ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
        const auto impl = weak.lock();
        COREWEBVIEW2_KEY_EVENT_KIND kind{};
        UINT key = 0;
        if (!impl || FAILED(args->get_KeyEventKind(&kind)) || FAILED(args->get_VirtualKey(&key)))
            return;
        if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
            kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)
            return;
        const bool control = GetKeyState(VK_CONTROL) < 0;
        if (control && (key == 'C' || key == 'A')) return;
        if (key == VK_UP || key == VK_DOWN || key == VK_PRIOR || key == VK_NEXT || key == VK_HOME ||
            key == VK_END || key == VK_TAB || key == VK_SPACE)
            return;
        args->put_Handled(TRUE);
        SetFocus(impl->window);
        if (key != VK_ESCAPE)
            SendMessageW(impl->window,
                         kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN ? WM_KEYDOWN : WM_SYSKEYDOWN,
                         key, 1);
    };

    const auto on_controller = [=](HRESULT code, ICoreWebView2Controller* controller) {
        const auto impl = weak.lock();
        if (!impl) {
            if (controller != nullptr) controller->Close();
            return;
        }
        if (FAILED(code) || controller == nullptr ||
            FAILED(controller->get_CoreWebView2(&impl->view))) {
            impl->fail(code);
            return;
        }
        impl->controller = controller;
        impl->restrict();
        impl->map();
        impl->place();
        EventRegistrationToken token{};
        impl->view->add_NavigationCompleted(
            handler<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*,
                    ICoreWebView2NavigationCompletedEventArgs*>(on_ready)
                .Get(),
            &token);
        impl->view->add_WebMessageReceived(
            handler<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*,
                    ICoreWebView2WebMessageReceivedEventArgs*>(on_message)
                .Get(),
            &token);
        impl->view->add_NavigationStarting(
            handler<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*,
                    ICoreWebView2NavigationStartingEventArgs*>(on_navigate)
                .Get(),
            &token);
        impl->view->add_NewWindowRequested(
            handler<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*,
                    ICoreWebView2NewWindowRequestedEventArgs*>(on_window)
                .Get(),
            &token);
        controller->add_AcceleratorKeyPressed(
            handler<ICoreWebView2AcceleratorKeyPressedEventHandler, ICoreWebView2Controller*,
                    ICoreWebView2AcceleratorKeyPressedEventArgs*>(on_key)
                .Get(),
            &token);
        impl->view->NavigateToString(base::widen(impl->html).c_str());
    };
    const auto on_environment = [weak, on_controller](HRESULT code,
                                                      ICoreWebView2Environment* environment) {
        const auto impl = weak.lock();
        if (!impl) return;
        if (SUCCEEDED(code) && environment != nullptr)
            code = environment->CreateCoreWebView2Controller(
                impl->window, handler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                                      HRESULT, ICoreWebView2Controller*>(on_controller)
                                  .Get());
        if (FAILED(code)) impl->fail(code);
    };
    const HRESULT started = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, data_folder().c_str(), nullptr,
        handler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT,
                ICoreWebView2Environment*>(on_environment)
            .Get());
    if (FAILED(started)) impl_->fail(started);
}

WebView::~WebView() {
    if (impl_->controller) impl_->controller->Close();
}

void WebView::place(const TextArea& area, bool visible) {
    const bool same = area.x == impl_->area.x && area.y == impl_->area.y &&
                      area.width == impl_->area.width && area.height == impl_->area.height &&
                      visible == impl_->visible;
    if (same) return;
    impl_->area = area;
    impl_->visible = visible;
    impl_->place();
}

void WebView::map_folder(const std::filesystem::path& folder) {
    if (folder == impl_->folder) return;
    impl_->folder = folder;
    impl_->map();
}

void WebView::post(std::string_view json) {
    if (impl_->ready) impl_->view->PostWebMessageAsJson(base::widen(json).c_str());
}

} // namespace velox::platform
