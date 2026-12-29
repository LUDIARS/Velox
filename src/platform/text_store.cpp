// Domain: platform
#include "text_store.h"

#include "velox/base/wide.h"

#include <olectl.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace velox::platform {
namespace {

using Microsoft::WRL::ComPtr;
constexpr TsViewCookie kView = 1;

struct Variant {
    VARIANT value;
    Variant() noexcept { VariantInit(&value); }
    ~Variant() { VariantClear(&value); }
    Variant(const Variant&) = delete;
    Variant& operator=(const Variant&) = delete;
};

/// range の位置。[begin, end)
std::optional<std::pair<LONG, LONG>> extent(ITfRange* range) {
    ComPtr<ITfRangeACP> positions;
    LONG start = 0;
    LONG length = 0;
    if (range == nullptr || FAILED(range->QueryInterface(IID_PPV_ARGS(&positions))) ||
        FAILED(positions->GetExtent(&start, &length)))
        return std::nullopt;
    return std::pair{start, start + length};
}

} // namespace

TextStore::TextStore(HWND window, TextService::Callbacks callbacks)
    : window_(window), callbacks_(std::move(callbacks)) {}

void TextStore::set_attributes(ComPtr<ITfCategoryMgr> categories,
                               ComPtr<ITfDisplayAttributeMgr> attributes) {
    categories_ = std::move(categories);
    attributes_ = std::move(attributes);
}

void TextStore::set_area(const std::optional<TextArea>& area) {
    area_ = area;
    if (sink_ && lock_ == 0) sink_->OnLayoutChange(TS_LC_CHANGE, kView);
}

HRESULT TextStore::QueryInterface(REFIID id, void** out) {
    if (out == nullptr) return E_POINTER;
    *out = nullptr;
    if (IsEqualIID(id, __uuidof(IUnknown)) || IsEqualIID(id, __uuidof(ITextStoreACP))) {
        *out = static_cast<ITextStoreACP*>(this);
    } else if (IsEqualIID(id, __uuidof(ITfContextOwnerCompositionSink))) {
        *out = static_cast<ITfContextOwnerCompositionSink*>(this);
    } else if (IsEqualIID(id, __uuidof(ITfTextEditSink))) {
        *out = static_cast<ITfTextEditSink*>(this);
    } else {
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

ULONG TextStore::AddRef() { return ++references_; }
ULONG TextStore::Release() {
    const ULONG left = --references_;
    if (left == 0)
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): COM の参照カウントが持ち主 (§C2.2)
        delete this;
    return left;
}

HRESULT TextStore::AdviseSink(REFIID id, IUnknown* sink, DWORD /*mask*/) {
    if (sink == nullptr || !IsEqualIID(id, __uuidof(ITextStoreACPSink))) return E_INVALIDARG;
    if (sink_) return CONNECT_E_ADVISELIMIT;
    return sink->QueryInterface(IID_PPV_ARGS(&sink_));
}

HRESULT TextStore::UnadviseSink(IUnknown* /*sink*/) {
    sink_.Reset();
    return S_OK;
}

HRESULT TextStore::RequestLock(DWORD flags, HRESULT* session) {
    if (session == nullptr) return E_INVALIDARG;
    if (!sink_) return E_FAIL;
    if (lock_ != 0) {
        if ((flags & TS_LF_SYNC) != 0) {
            *session = TS_E_SYNCHRONOUS;
            return S_OK;
        }
        pending_lock_ = flags & TS_LF_READWRITE;
        *session = TS_S_ASYNC;
        return S_OK;
    }
    lock_ = flags & TS_LF_READWRITE;
    *session = sink_->OnLockGranted(lock_);
    while (const DWORD pending = std::exchange(pending_lock_, 0)) {
        lock_ = pending;
        sink_->OnLockGranted(pending);
    }
    lock_ = 0;
    flush();
    return S_OK;
}

HRESULT TextStore::GetStatus(TS_STATUS* status) {
    if (status == nullptr) return E_INVALIDARG;
    *status = {.dwDynamicFlags = 0, .dwStaticFlags = TS_SS_TRANSITORY | TS_SS_NOHIDDENTEXT};
    return S_OK;
}

HRESULT TextStore::QueryInsert(LONG start, LONG end, ULONG /*count*/, LONG* result_start,
                               LONG* result_end) {
    if (result_start == nullptr || result_end == nullptr || start < 0 || start > end ||
        end > size())
        return E_INVALIDARG;
    *result_start = start;
    *result_end = end;
    return S_OK;
}

HRESULT TextStore::GetSelection(ULONG index, ULONG count, TS_SELECTION_ACP* selection,
                                ULONG* fetched) {
    if (selection == nullptr || fetched == nullptr) return E_INVALIDARG;
    *fetched = 0;
    if (!locked(TS_LF_READ)) return TS_E_NOLOCK;
    if (count == 0 || (index != 0 && index != static_cast<ULONG>(TS_DEFAULT_SELECTION)))
        return TS_E_NOSELECTION;
    *selection = {.acpStart = selection_start_,
                  .acpEnd = selection_end_,
                  .style = {.ase = TS_AE_END, .fInterimChar = FALSE}};
    *fetched = 1;
    return S_OK;
}

HRESULT TextStore::SetSelection(ULONG count, const TS_SELECTION_ACP* selection) {
    if (!locked(TS_LF_READWRITE)) return TS_E_NOLOCK;
    if (count == 0 || selection == nullptr) return E_INVALIDARG;
    if (selection->acpStart < 0 || selection->acpStart > selection->acpEnd ||
        selection->acpEnd > size())
        return TS_E_INVALIDPOS;
    selection_start_ = selection->acpStart;
    selection_end_ = selection->acpEnd;
    return S_OK;
}

HRESULT TextStore::GetText(LONG start, LONG end, WCHAR* plain, ULONG plain_capacity,
                           ULONG* plain_length, TS_RUNINFO* runs, ULONG run_capacity,
                           ULONG* run_count, LONG* next) {
    if (plain_length == nullptr || run_count == nullptr || next == nullptr) return E_INVALIDARG;
    if (!locked(TS_LF_READ)) return TS_E_NOLOCK;
    if (end == -1) end = size();
    if (start < 0 || start > end || end > size()) return TS_E_INVALIDPOS;
    LONG length = end - start;
    if (plain_capacity > 0) length = std::min(length, static_cast<LONG>(plain_capacity));
    if (plain != nullptr && plain_capacity > 0) std::copy_n(text_.data() + start, length, plain);
    *plain_length = plain_capacity > 0 ? static_cast<ULONG>(length) : 0;
    *run_count = 0;
    if (runs != nullptr && run_capacity > 0) {
        runs[0] = {.uCount = static_cast<ULONG>(length), .type = TS_RT_PLAIN};
        *run_count = 1;
    }
    *next = start + length;
    return S_OK;
}

void TextStore::replace(LONG start, LONG end, const WCHAR* text, ULONG length,
                        TS_TEXTCHANGE* change) {
    text_.replace(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start),
                  text != nullptr ? text : L"", text != nullptr ? length : 0);
    selection_start_ = selection_end_ = start + static_cast<LONG>(length);
    if (change != nullptr)
        *change = {.acpStart = start, .acpOldEnd = end, .acpNewEnd = selection_end_};
}

HRESULT TextStore::SetText(DWORD /*flags*/, LONG start, LONG end, const WCHAR* text, ULONG length,
                           TS_TEXTCHANGE* change) {
    if (!locked(TS_LF_READWRITE)) return TS_E_NOLOCK;
    if (start < 0 || start > end || end > size()) return TS_E_INVALIDPOS;
    replace(start, end, text, length, change);
    return S_OK;
}

HRESULT TextStore::GetFormattedText(LONG, LONG, IDataObject**) { return E_NOTIMPL; }
HRESULT TextStore::GetEmbedded(LONG, REFGUID, REFIID, IUnknown**) { return E_NOTIMPL; }
HRESULT TextStore::QueryInsertEmbedded(const GUID*, const FORMATETC*, BOOL* insertable) {
    if (insertable == nullptr) return E_INVALIDARG;
    *insertable = FALSE;
    return S_OK;
}
HRESULT TextStore::InsertEmbedded(DWORD, LONG, LONG, IDataObject*, TS_TEXTCHANGE*) {
    return E_NOTIMPL;
}
HRESULT TextStore::InsertEmbeddedAtSelection(DWORD, IDataObject*, LONG*, LONG*, TS_TEXTCHANGE*) {
    return E_NOTIMPL;
}

HRESULT TextStore::InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length, LONG* start,
                                         LONG* end, TS_TEXTCHANGE* change) {
    if ((flags & TS_IAS_QUERYONLY) != 0) {
        if (!locked(TS_LF_READ)) return TS_E_NOLOCK;
        if (start != nullptr) *start = selection_start_;
        if (end != nullptr) *end = selection_end_;
        return S_OK;
    }
    if (!locked(TS_LF_READWRITE)) return TS_E_NOLOCK;
    const LONG at = selection_start_;
    replace(selection_start_, selection_end_, text, length, change);
    if (start != nullptr) *start = at;
    if (end != nullptr) *end = selection_end_;
    return S_OK;
}

HRESULT TextStore::RequestSupportedAttrs(DWORD, ULONG, const TS_ATTRID*) { return S_OK; }
HRESULT TextStore::RequestAttrsAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) { return S_OK; }
HRESULT TextStore::RequestAttrsTransitioningAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) {
    return S_OK;
}
HRESULT TextStore::FindNextAttrTransition(LONG, LONG, ULONG, const TS_ATTRID*, DWORD, LONG* next,
                                          BOOL* found, LONG* offset) {
    if (next == nullptr || found == nullptr || offset == nullptr) return E_INVALIDARG;
    *next = 0;
    *found = FALSE;
    *offset = 0;
    return S_OK;
}
HRESULT TextStore::RetrieveRequestedAttrs(ULONG, TS_ATTRVAL*, ULONG* fetched) {
    if (fetched == nullptr) return E_INVALIDARG;
    *fetched = 0;
    return S_OK;
}

HRESULT TextStore::GetEndACP(LONG* end) {
    if (end == nullptr) return E_INVALIDARG;
    if (!locked(TS_LF_READ)) return TS_E_NOLOCK;
    *end = size();
    return S_OK;
}

HRESULT TextStore::GetActiveView(TsViewCookie* view) {
    if (view == nullptr) return E_INVALIDARG;
    *view = kView;
    return S_OK;
}

HRESULT TextStore::GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG*) { return E_NOTIMPL; }

HRESULT TextStore::GetTextExt(TsViewCookie /*view*/, LONG /*start*/, LONG /*end*/, RECT* rect,
                              BOOL* clipped) {
    if (rect == nullptr || clipped == nullptr) return E_INVALIDARG;
    if (!locked(TS_LF_READ)) return TS_E_NOLOCK;
    if (!area_) return TS_E_NOLAYOUT;
    POINT corners[2] = {{std::lround(area_->x), std::lround(area_->y)},
                        {std::lround(area_->x + std::max(area_->width, 1.0F)),
                         std::lround(area_->y + area_->height)}};
    MapWindowPoints(window_, nullptr, corners, 2);
    *rect = {corners[0].x, corners[0].y, corners[1].x, corners[1].y};
    *clipped = FALSE;
    return S_OK;
}

HRESULT TextStore::GetScreenExt(TsViewCookie /*view*/, RECT* rect) {
    if (rect == nullptr) return E_INVALIDARG;
    RECT client{};
    GetClientRect(window_, &client);
    POINT corners[2] = {{client.left, client.top}, {client.right, client.bottom}};
    MapWindowPoints(window_, nullptr, corners, 2);
    *rect = {corners[0].x, corners[0].y, corners[1].x, corners[1].y};
    return S_OK;
}

HRESULT TextStore::GetWnd(TsViewCookie /*view*/, HWND* window) {
    if (window == nullptr) return E_INVALIDARG;
    *window = window_;
    return S_OK;
}

HRESULT TextStore::OnStartComposition(ITfCompositionView* composition, BOOL* accepted) {
    if (accepted == nullptr) return E_INVALIDARG;
    composition_ = composition;
    *accepted = TRUE;
    return S_OK;
}
HRESULT TextStore::OnUpdateComposition(ITfCompositionView* /*composition*/, ITfRange* /*range*/) {
    return S_OK;
}
HRESULT TextStore::OnEndComposition(ITfCompositionView* /*composition*/) {
    composition_.Reset();
    clauses_.clear();
    return S_OK;
}

bool TextStore::selected_clause(ITfProperty* property, TfEditCookie cookie, ITfRange* range) const {
    Variant atom;
    if (property->GetValue(cookie, range, &atom.value) != S_OK || atom.value.vt != VT_I4)
        return false;
    GUID guid{};
    ComPtr<ITfDisplayAttributeInfo> info;
    TF_DISPLAYATTRIBUTE look{};
    if (FAILED(categories_->GetGUID(static_cast<TfGuidAtom>(atom.value.lVal), &guid)) ||
        FAILED(attributes_->GetDisplayAttributeInfo(guid, &info, nullptr)) || !info ||
        FAILED(info->GetAttributeInfo(&look)))
        return false;
    return look.bAttr == TF_ATTR_TARGET_CONVERTED || look.bAttr == TF_ATTR_TARGET_NOTCONVERTED;
}

HRESULT TextStore::OnEndEdit(ITfContext* context, TfEditCookie cookie, ITfEditRecord* /*record*/) {
    clauses_.clear();
    ComPtr<ITfRange> range;
    ComPtr<ITfProperty> property;
    ComPtr<IEnumTfRanges> ranges;
    if (!composition_ || !categories_ || !attributes_ || context == nullptr ||
        FAILED(composition_->GetRange(&range)) ||
        FAILED(context->GetProperty(GUID_PROP_ATTRIBUTE, &property)) ||
        FAILED(property->EnumRanges(cookie, &ranges, range.Get())))
        return S_OK;
    ComPtr<ITfRange> clause;
    while (ranges->Next(1, clause.ReleaseAndGetAddressOf(), nullptr) == S_OK)
        if (const auto at = extent(clause.Get()))
            clauses_.push_back(
                {at->first, at->second, selected_clause(property.Get(), cookie, clause.Get())});
    return S_OK;
}

void TextStore::flush() {
    if (lock_ != 0) return;
    const std::wstring_view all = text_;
    std::size_t start = all.size();
    if (composition_) {
        ComPtr<ITfRange> range;
        if (SUCCEEDED(composition_->GetRange(&range)))
            if (const auto at = extent(range.Get()))
                start = std::min(static_cast<std::size_t>(std::max(at->first, 0L)), all.size());
    }
    if (start > committed_) {
        std::string fixed = base::narrow(all.substr(committed_, start - committed_));
        committed_ = start;
        if (std::exchange(composed_, false)) callbacks_.compose({});
        callbacks_.commit(std::move(fixed));
    }
    if (composition_) {
        // UTF-16 の位置を、変換中の文字の UTF-8 のバイト位置に直す。
        const auto bytes = [&](LONG at) {
            const std::size_t position =
                std::clamp(static_cast<std::size_t>(std::max(at, 0L)), start, all.size());
            return base::narrow(all.substr(start, position - start)).size();
        };
        Composition composition;
        composition.text = base::narrow(all.substr(start));
        composition.caret = bytes(selection_end_);
        for (const auto& clause : clauses_)
            composition.clauses.push_back(
                {bytes(clause.begin), bytes(clause.end), clause.selected});
        if (composition.clauses.empty() && !composition.text.empty())
            composition.clauses.push_back({0, composition.text.size(), false});
        composed_ = !composition.text.empty();
        callbacks_.compose(std::move(composition));
        return;
    }
    if (std::exchange(composed_, false)) callbacks_.compose({});
    if (text_.empty()) return;
    // 確定した分を手放し、IME にも空になったことを伝える。
    const TS_TEXTCHANGE change{.acpStart = 0, .acpOldEnd = size(), .acpNewEnd = 0};
    text_.clear();
    committed_ = 0;
    selection_start_ = selection_end_ = 0;
    if (!sink_) return;
    sink_->OnTextChange(0, &change);
    sink_->OnSelectionChange();
    sink_->OnLayoutChange(TS_LC_CHANGE, kView);
}

} // namespace velox::platform
