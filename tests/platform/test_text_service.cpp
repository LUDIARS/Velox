// Domain: platform
// IME の代わりに自分で TSF の編集を行い、変換中の文字と確定した文字が正しく届くことを確かめる。
#include "../../src/platform/text_service.h"

#include <lapilli/test/check.hpp>

#include <msctf.h>
#include <wrl/client.h>

#include <functional>
#include <utility>
#include <vector>

using namespace velox::platform;
using Microsoft::WRL::ComPtr;

namespace {

/// 渡した関数を 1 回の編集として行う。スタックに置いて、同期で終わる編集にだけ使う。
class Edit final : public ITfEditSession {
public:
    explicit Edit(std::function<HRESULT(TfEditCookie)> body) : body_(std::move(body)) {}
    IFACEMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (!IsEqualIID(id, __uuidof(IUnknown)) && !IsEqualIID(id, __uuidof(ITfEditSession)))
            return E_NOINTERFACE;
        *out = static_cast<ITfEditSession*>(this);
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }
    IFACEMETHODIMP DoEditSession(TfEditCookie cookie) override { return body_(cookie); }

private:
    std::function<HRESULT(TfEditCookie)> body_;
};

struct Fixture {
    HWND window = nullptr;
    std::unique_ptr<TextService> service;
    std::vector<std::string> log; // "=文字" は確定、"~文字" は変換中
    ComPtr<ITfComposition> composition;

    Fixture() {
        static_cast<void>(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        window = CreateWindowExW(0, L"STATIC", L"velox test", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200,
                                 nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        service = TextService::create(
            window, {.commit = [this](std::string text) { log.push_back("=" + text); },
                     .compose =
                         [this](Composition now) {
                             log.push_back("~" + now.text + "|" + std::to_string(now.caret));
                         }});
    }
    ~Fixture() {
        composition.Reset();
        service.reset();
        DestroyWindow(window);
        CoUninitialize();
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    HRESULT edit(std::function<HRESULT(TfEditCookie)> body) const {
        Edit session(std::move(body));
        HRESULT result = E_FAIL;
        const HRESULT requested = service->context()->RequestEditSession(
            service->client(), &session, TF_ES_SYNC | TF_ES_READWRITE, &result);
        return FAILED(requested) ? requested : result;
    }
    HRESULT insertion(TfEditCookie cookie, const wchar_t* text, LONG length, DWORD flags,
                      ComPtr<ITfRange>& range) const {
        ComPtr<ITfInsertAtSelection> insert;
        const HRESULT result = service->context()->QueryInterface(IID_PPV_ARGS(&insert));
        return FAILED(result) ? result
                              : insert->InsertTextAtSelection(cookie, flags, text, length, &range);
    }
    HRESULT compose(const std::wstring& text) {
        return edit([&](TfEditCookie cookie) {
            ComPtr<ITfRange> range;
            if (!composition) {
                ComPtr<ITfContextComposition> compositions;
                HRESULT result = service->context()->QueryInterface(IID_PPV_ARGS(&compositions));
                if (SUCCEEDED(result))
                    result = insertion(cookie, nullptr, 0, TF_IAS_QUERYONLY, range);
                if (SUCCEEDED(result))
                    result =
                        compositions->StartComposition(cookie, range.Get(), nullptr, &composition);
                if (FAILED(result) || !composition) return FAILED(result) ? result : E_FAIL;
            } else if (const HRESULT result = composition->GetRange(&range); FAILED(result)) {
                return result;
            }
            HRESULT result = range->SetText(cookie, 0, text.data(), static_cast<LONG>(text.size()));
            if (SUCCEEDED(result)) result = range->Collapse(cookie, TF_ANCHOR_END);
            TF_SELECTION selection{range.Get(), {TF_AE_END, FALSE}};
            return FAILED(result) ? result
                                  : service->context()->SetSelection(cookie, 1, &selection);
        });
    }
};

} // namespace

LAPILLI_TEST("変換中の文字が変わるたびに届き、確定すると一度だけ本文へ渡る") {
    Fixture fixture;
    LAPILLI_CHECK(fixture.service != nullptr);
    LAPILLI_CHECK(SUCCEEDED(fixture.compose(L"か")));
    LAPILLI_CHECK(SUCCEEDED(fixture.compose(L"かんじ")));
    LAPILLI_CHECK(SUCCEEDED(fixture.compose(L"漢字")));
    LAPILLI_CHECK(SUCCEEDED(fixture.edit(
        [&](TfEditCookie cookie) { return fixture.composition->EndComposition(cookie); })));
    fixture.composition.Reset();
    const std::vector<std::string> expected{"~か|3", "~かんじ|9", "~漢字|6", "~|0", "=漢字"};
    LAPILLI_CHECK(fixture.log == expected);

    // 続けてもう一度変換しても、前の文字は混ざらない。
    fixture.log.clear();
    LAPILLI_CHECK(SUCCEEDED(fixture.compose(L"b")));
    LAPILLI_CHECK((fixture.log == std::vector<std::string>{"~b|1"}));
}

LAPILLI_TEST("変換の途中で本文の側から終わらせると、そこまでの文字が確定する") {
    Fixture fixture;
    LAPILLI_CHECK(SUCCEEDED(fixture.compose(L"とちゅう")));
    fixture.log.clear();
    fixture.service->finish();
    fixture.composition.Reset();
    LAPILLI_CHECK((fixture.log == std::vector<std::string>{"~|0", "=とちゅう"}));
    fixture.service->finish();
    LAPILLI_CHECK_EQ(fixture.log.size(), std::size_t{2});
}

LAPILLI_TEST("変換を通らない文字 (絵文字パネルや音声入力) も確定した文字として届く") {
    Fixture fixture;
    const auto result = fixture.edit([&](TfEditCookie cookie) {
        ComPtr<ITfRange> range;
        return fixture.insertion(cookie, L"\xD83D\xDE00", 2, 0, range);
    });
    LAPILLI_CHECK(SUCCEEDED(result));
    LAPILLI_CHECK((fixture.log == std::vector<std::string>{"=😀"}));
}
