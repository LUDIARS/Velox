// Domain: platform
// Windows の文字入力 (TSF)。IME とやり取りし、確定した文字と変換中の文字を渡す。
#pragma once
#include "velox/platform/events.h"
#include "velox/platform/window.h"

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

struct ITfContext;

namespace velox::platform {

/// Thread-safety: main-thread-only (COM の STA)
class TextService {
public:
    struct Callbacks {
        std::function<void(std::string)> commit;  // 確定した文字
        std::function<void(Composition)> compose; // 変換中の文字。空なら終わった
    };
    /// TSF が使えなければ null。そのときは WM_CHAR の文字だけが入る。
    [[nodiscard]] static std::unique_ptr<TextService> create(HWND window, Callbacks callbacks);
    ~TextService();
    TextService(const TextService&) = delete;
    TextService& operator=(const TextService&) = delete;

    /// IME がこのキーを使ったら true。呼び出し側はそのメッセージを配らない。
    [[nodiscard]] bool consumes(const MSG& message);
    void set_area(const std::optional<TextArea>& area);
    /// 変換中の文字を確定させる。
    void finish();
    /// テストで IME の代わりをするための口。
    [[nodiscard]] ITfContext* context() const noexcept;
    [[nodiscard]] DWORD client() const noexcept;

private:
    struct Impl;
    explicit TextService(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::platform
