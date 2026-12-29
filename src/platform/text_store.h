// Domain: platform
// TSF から見える本文。IME が書いている途中の文字だけを持ち、確定した分は本文へ渡して手放す。
#pragma once
#include <windows.h>
// windows.h の後に読むもの
#include "text_service.h"

#include <msctf.h>
#include <textstor.h>
#include <wrl/client.h>

#include <optional>
#include <string>
#include <vector>

namespace velox::platform {

/// Thread-safety: main-thread-only (COM の STA)
class TextStore final : public ITextStoreACP,
                        public ITfContextOwnerCompositionSink,
                        public ITfTextEditSink {
public:
    TextStore(HWND window, TextService::Callbacks callbacks);
    TextStore(const TextStore&) = delete;
    TextStore& operator=(const TextStore&) = delete;

    void set_area(const std::optional<TextArea>& area);
    /// ロックの外で呼ばれた変更 (変換の打ち切りなど) を本文へ渡す。
    void flush();
    /// 変換の対象の文節を見分けるための窓口。
    void set_attributes(Microsoft::WRL::ComPtr<ITfCategoryMgr> categories,
                        Microsoft::WRL::ComPtr<ITfDisplayAttributeMgr> attributes);

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID id, void** out) override;
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;

    // ITextStoreACP
    IFACEMETHODIMP AdviseSink(REFIID id, IUnknown* sink, DWORD mask) override;
    IFACEMETHODIMP UnadviseSink(IUnknown* sink) override;
    IFACEMETHODIMP RequestLock(DWORD flags, HRESULT* session) override;
    IFACEMETHODIMP GetStatus(TS_STATUS* status) override;
    IFACEMETHODIMP QueryInsert(LONG start, LONG end, ULONG count, LONG* result_start,
                               LONG* result_end) override;
    IFACEMETHODIMP GetSelection(ULONG index, ULONG count, TS_SELECTION_ACP* selection,
                                ULONG* fetched) override;
    IFACEMETHODIMP SetSelection(ULONG count, const TS_SELECTION_ACP* selection) override;
    IFACEMETHODIMP GetText(LONG start, LONG end, WCHAR* plain, ULONG plain_capacity,
                           ULONG* plain_length, TS_RUNINFO* runs, ULONG run_capacity,
                           ULONG* run_count, LONG* next) override;
    IFACEMETHODIMP SetText(DWORD flags, LONG start, LONG end, const WCHAR* text, ULONG length,
                           TS_TEXTCHANGE* change) override;
    IFACEMETHODIMP GetFormattedText(LONG start, LONG end, IDataObject** out) override;
    IFACEMETHODIMP GetEmbedded(LONG at, REFGUID service, REFIID id, IUnknown** out) override;
    IFACEMETHODIMP QueryInsertEmbedded(const GUID* service, const FORMATETC* format,
                                       BOOL* insertable) override;
    IFACEMETHODIMP InsertEmbedded(DWORD flags, LONG start, LONG end, IDataObject* data,
                                  TS_TEXTCHANGE* change) override;
    IFACEMETHODIMP InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length, LONG* start,
                                         LONG* end, TS_TEXTCHANGE* change) override;
    IFACEMETHODIMP InsertEmbeddedAtSelection(DWORD flags, IDataObject* data, LONG* start, LONG* end,
                                             TS_TEXTCHANGE* change) override;
    IFACEMETHODIMP RequestSupportedAttrs(DWORD flags, ULONG count,
                                         const TS_ATTRID* wanted) override;
    IFACEMETHODIMP RequestAttrsAtPosition(LONG at, ULONG count, const TS_ATTRID* wanted,
                                          DWORD flags) override;
    IFACEMETHODIMP RequestAttrsTransitioningAtPosition(LONG at, ULONG count,
                                                       const TS_ATTRID* wanted,
                                                       DWORD flags) override;
    IFACEMETHODIMP FindNextAttrTransition(LONG start, LONG halt, ULONG count,
                                          const TS_ATTRID* wanted, DWORD flags, LONG* next,
                                          BOOL* found, LONG* offset) override;
    IFACEMETHODIMP RetrieveRequestedAttrs(ULONG count, TS_ATTRVAL* values, ULONG* fetched) override;
    IFACEMETHODIMP GetEndACP(LONG* end) override;
    IFACEMETHODIMP GetActiveView(TsViewCookie* view) override;
    IFACEMETHODIMP GetACPFromPoint(TsViewCookie view, const POINT* point, DWORD flags,
                                   LONG* at) override;
    IFACEMETHODIMP GetTextExt(TsViewCookie view, LONG start, LONG end, RECT* rect,
                              BOOL* clipped) override;
    IFACEMETHODIMP GetScreenExt(TsViewCookie view, RECT* rect) override;
    IFACEMETHODIMP GetWnd(TsViewCookie view, HWND* window) override;

    // ITfContextOwnerCompositionSink
    IFACEMETHODIMP OnStartComposition(ITfCompositionView* composition, BOOL* accepted) override;
    IFACEMETHODIMP OnUpdateComposition(ITfCompositionView* composition, ITfRange* range) override;
    IFACEMETHODIMP OnEndComposition(ITfCompositionView* composition) override;

    // ITfTextEditSink
    IFACEMETHODIMP OnEndEdit(ITfContext* context, TfEditCookie cookie,
                             ITfEditRecord* record) override;

private:
    ~TextStore() = default; // 参照が無くなったら Release が消す
    struct Span {
        LONG begin = 0, end = 0;
        bool selected = false;
    };
    [[nodiscard]] LONG size() const noexcept { return static_cast<LONG>(text_.size()); }
    [[nodiscard]] bool locked(DWORD flags) const noexcept { return (lock_ & flags) == flags; }
    [[nodiscard]] bool selected_clause(ITfProperty* property, TfEditCookie cookie,
                                       ITfRange* range) const;
    void replace(LONG start, LONG end, const WCHAR* text, ULONG length, TS_TEXTCHANGE* change);

    HWND window_ = nullptr;
    TextService::Callbacks callbacks_;
    Microsoft::WRL::ComPtr<ITextStoreACPSink> sink_;
    Microsoft::WRL::ComPtr<ITfCompositionView> composition_;
    Microsoft::WRL::ComPtr<ITfCategoryMgr> categories_;
    Microsoft::WRL::ComPtr<ITfDisplayAttributeMgr> attributes_;
    std::wstring text_;
    LONG selection_start_ = 0;
    LONG selection_end_ = 0;
    std::size_t committed_ = 0; // text_ のうち本文へ渡し終えた長さ
    std::vector<Span> clauses_;
    std::optional<TextArea> area_;
    DWORD lock_ = 0;
    DWORD pending_lock_ = 0;
    ULONG references_ = 1;
    bool composed_ = false; // 変換中の文字を渡してある
};

} // namespace velox::platform
