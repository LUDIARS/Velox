// Domain: platform
#include "velox/platform/web_view.h"

#include <SDL3/SDL_misc.h>

namespace velox::platform {

struct WebView::Impl {};

bool open_external(std::string_view url) {
    const bool safe =
        url.starts_with("https://") || url.starts_with("http://") || url.starts_with("mailto:");
    return safe && SDL_OpenURL(std::string(url).c_str());
}

bool open_page(const std::filesystem::path& file) {
    return SDL_OpenURL(("file://" + file.string()).c_str());
}

bool WebView::available() noexcept { return false; }
WebView::WebView(const Window&, std::string, Events) {}
WebView::~WebView() = default;
void WebView::place(const TextArea&, bool) {}
void WebView::map_folder(const std::filesystem::path&) {}
void WebView::post(std::string_view) {}

} // namespace velox::platform
