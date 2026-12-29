// Domain: platform
// エディタのウィンドウ 1 つと、クリップボードなど OS の機能。Windows は Win32 と TSF、Linux は SDL3
// で実装する。
#pragma once
#include "velox/platform/events.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace velox::platform {

/// ウィンドウを作れないときなど、画面を持たないまま終わる前に利用者へ伝える。
void show_failure(std::string_view message);

enum class WindowError : std::uint8_t { Unavailable };
[[nodiscard]] std::string_view to_string(WindowError error) noexcept;

/// 描く側に渡すウィンドウの素性。
struct NativeWindow {
    enum class Type : std::uint8_t { Win32, Xlib, Wayland };
    Type type = Type::Win32;
    void* display = nullptr;
    void* window = nullptr;
    std::uint64_t xid = 0;
};

/// 物理ピクセルの範囲。IME の候補の窓を出す位置に使う。
struct TextArea {
    float x = 0, y = 0, width = 0, height = 0;
};

enum class Cursor : std::uint8_t { Arrow, Text, ResizeHorizontal, Hand };

/// Thread-safety: main-thread-only (wake だけは thread-safe)
class Window {
public:
    [[nodiscard]] static std::expected<Window, WindowError> create(std::string_view title,
                                                                   int width, int height);
    ~Window();
    Window(Window&&) noexcept;
    Window& operator=(Window&&) noexcept;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    /// 届いている出来事を out に足す。wait が true で何も無ければ、届くか timeout_ms
    /// が過ぎるまで待つ (負なら待ち続ける)。
    void poll(std::vector<Event>& out, bool wait, int timeout_ms = -1);
    /// poll で待っているスレッドを起こす。
    [[nodiscard]] std::function<void()> waker() const;

    [[nodiscard]] NativeWindow native() const noexcept;
    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> pixel_size() const noexcept;
    /// 96 DPI を 1 とする表示の倍率。
    [[nodiscard]] float scale() const noexcept;
    [[nodiscard]] bool dark_mode() const noexcept; // OS の設定
    /// タイトルバーの明暗を本文に合わせる。
    void set_dark_frame(bool dark);
    /// ウィンドウの大きさを変えている間など、OS が poll を返さないときに出来事を渡す先。
    void set_modal_handler(std::function<void(std::vector<Event>&)> handler);

    void show();
    /// 上の行から 0xFFRRGGBB の画素を、ウィンドウの全体に出す。空なら、そのための資源を返す。
    /// 出せない環境では false。
    bool show_pixels(std::span<const std::uint32_t> pixels, std::uint32_t width,
                     std::uint32_t height);
    /// ほかのスレッドからウィンドウへの呼び出しに答えながら、少し待つ。
    void answer();
    /// 手前に出す。しまってあれば元に戻す。
    void raise();
    void set_title(std::string_view title);
    void set_cursor(Cursor cursor);
    /// 文字を入れる場所。IME がここを基準に候補を出す。nullopt なら文字の入力を受けない。
    void set_text_area(std::optional<TextArea> area);
    /// 変換を終わらせ、その結果の出来事を out に足す。カーソルを動かす前に呼ぶ。Windows
    /// では確定し、Linux では消える。
    void finish_composition(std::vector<Event>& out);

    [[nodiscard]] std::string clipboard() const;
    void set_clipboard(std::string_view utf8);

    /// ファイルを選ぶ窓を開く。取り消したら nullopt。
    [[nodiscard]] std::optional<std::filesystem::path> ask_open();
    [[nodiscard]] std::optional<std::filesystem::path> ask_open_folder();
    [[nodiscard]] std::optional<std::filesystem::path> ask_save(
        const std::filesystem::path& suggestion);

    struct Impl; // OS ごとの中身。実装のファイルだけが知っている

private:
    explicit Window(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace velox::platform
