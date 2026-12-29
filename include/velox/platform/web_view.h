// Domain: platform
// ウィンドウの中に置く、Web の画面。Windows は WebView2。ほかの OS では使えない。
#pragma once
#include "velox/platform/window.h"

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace velox::platform {

/// http(s) か mailto の行き先を、既定のブラウザーなどで開く。それ以外は開かずに false。
bool open_external(std::string_view url);
/// 自分で書いた HTML のファイルを、既定のブラウザーで開く。
bool open_page(const std::filesystem::path& file);

/// Thread-safety: main-thread-only
class WebView {
public:
    /// ページの中の画像などを読む、作り物のホスト名。map_folder
    /// で決めたフォルダーの中だけを見せる。
    static constexpr std::string_view kHost = "velox-preview.example";

    struct Events {
        std::function<void()> ready;                     // ページを読み終わった
        std::function<void(const std::string&)> message; // ページから届いた文字
        std::function<void(const std::string&)> failed;  // 使えない理由。画面に出せる文
    };
    [[nodiscard]] static bool available() noexcept;

    /// window の中に作り、html を開く。用意は裏で進み、できたら events.ready
    /// を呼ぶ。どの呼び出しも、window の出来事を読んでいる間に UI スレッドで起きる。
    WebView(const Window& window, std::string html, Events events);
    ~WebView();
    WebView(const WebView&) = delete;
    WebView& operator=(const WebView&) = delete;

    /// 置く場所 (物理ピクセル)。visible が false なら隠す。同じなら何もしない。
    void place(const TextArea& area, bool visible);
    /// kHost で見せるフォルダー。
    void map_folder(const std::filesystem::path& folder);
    /// JSON をページへ送る。ready の前に送ったものは捨てる。
    void post(std::string_view json);

    struct Impl;

private:
    std::shared_ptr<Impl> impl_; // 用意の途中の呼び戻しが weak_ptr で持つ
};

} // namespace velox::platform
