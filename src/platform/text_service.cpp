// Domain: platform
#include "text_service.h"

#include "text_store.h"
#include "velox/base/log.h"

#include <utility>

namespace velox::platform {

using Microsoft::WRL::ComPtr;

struct TextService::Impl {
    HWND window = nullptr;
    ComPtr<ITfThreadMgr> manager;
    ComPtr<ITfKeystrokeMgr> keys;
    ComPtr<ITfDocumentMgr> document;
    ComPtr<ITfContext> context;
    ComPtr<TextStore> store;
    TfClientId client = 0;
    bool active = false;
    TfEditCookie cookie = 0;
    DWORD edit_sink = TF_INVALID_COOKIE;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    ~Impl() {
        ComPtr<ITfSource> source;
        if (context && edit_sink != TF_INVALID_COOKIE && SUCCEEDED(context.As(&source)))
            source->UnadviseSink(edit_sink);
        if (manager && document) {
            ComPtr<ITfDocumentMgr> previous;
            manager->AssociateFocus(window, nullptr, &previous);
            document->Pop(TF_POPF_ALL);
        }
        if (active) manager->Deactivate();
    }

    HRESULT start(TextService::Callbacks callbacks) {
        HRESULT result = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                          IID_PPV_ARGS(&manager));
        if (SUCCEEDED(result)) result = manager->Activate(&client);
        active = manager && SUCCEEDED(result);
        if (SUCCEEDED(result)) result = manager.As(&keys);
        if (SUCCEEDED(result)) result = manager->CreateDocumentMgr(&document);
        if (FAILED(result)) return result;
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): COM の参照を渡す (§C2.2)
        store.Attach(new TextStore(window, std::move(callbacks)));
        result = document->CreateContext(client, 0, static_cast<ITextStoreACP*>(store.Get()),
                                         &context, &cookie);
        if (SUCCEEDED(result)) result = document->Push(context.Get());
        ComPtr<ITfSource> source;
        if (SUCCEEDED(result)) result = context.As(&source);
        if (SUCCEEDED(result))
            result = source->AdviseSink(__uuidof(ITfTextEditSink),
                                        static_cast<ITfTextEditSink*>(store.Get()), &edit_sink);
        if (FAILED(result)) return result;
        // 文節の見分けは、使えなくても変換はできる。
        ComPtr<ITfCategoryMgr> categories;
        ComPtr<ITfDisplayAttributeMgr> attributes;
        if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&categories))) &&
            SUCCEEDED(CoCreateInstance(CLSID_TF_DisplayAttributeMgr, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&attributes))))
            store->set_attributes(std::move(categories), std::move(attributes));
        ComPtr<ITfDocumentMgr> previous;
        return manager->AssociateFocus(window, document.Get(), &previous);
    }
};

TextService::TextService(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
TextService::~TextService() = default;

std::unique_ptr<TextService> TextService::create(HWND window, Callbacks callbacks) {
    auto impl = std::make_unique<Impl>();
    impl->window = window;
    if (const HRESULT result = impl->start(std::move(callbacks)); FAILED(result)) {
        base::log_error("IME (TSF) を使えません");
        return nullptr;
    }
    return std::unique_ptr<TextService>(new TextService(
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): 非公開のコンストラクター (§C2.2)
        std::move(impl)));
}

bool TextService::consumes(const MSG& message) {
    BOOL eaten = FALSE;
    switch (message.message) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            return impl_->keys->TestKeyDown(message.wParam, message.lParam, &eaten) == S_OK &&
                   eaten != FALSE &&
                   impl_->keys->KeyDown(message.wParam, message.lParam, &eaten) == S_OK &&
                   eaten != FALSE;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            return impl_->keys->TestKeyUp(message.wParam, message.lParam, &eaten) == S_OK &&
                   eaten != FALSE &&
                   impl_->keys->KeyUp(message.wParam, message.lParam, &eaten) == S_OK &&
                   eaten != FALSE;
        default: return false;
    }
}

void TextService::set_area(const std::optional<TextArea>& area) { impl_->store->set_area(area); }

void TextService::finish() {
    ComPtr<ITfContextOwnerCompositionServices> services;
    if (SUCCEEDED(impl_->context.As(&services))) services->TerminateComposition(nullptr);
    impl_->store->flush();
}

ITfContext* TextService::context() const noexcept { return impl_->context.Get(); }
DWORD TextService::client() const noexcept { return impl_->client; }

} // namespace velox::platform
