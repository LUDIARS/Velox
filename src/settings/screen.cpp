// Domain: settings
#include "velox/settings/screen.h"

#include <algorithm>
#include <array>
#include <utility>

namespace velox::settings {
namespace {

constexpr std::array<ScreenView, kScreenCount> kScreens{{
    {.screen = Screen::Standard,
     .id = "standard",
     .title = "標準",
     .tabs = true,
     .status = true,
     .scrollbar = true,
     .line_numbers = true,
     .ruler = true,
     .column_lines = true,
     .current_line = true},
    {.screen = Screen::Classic,
     .id = "classic",
     .title = "サクラエディタ風",
     .menu = true,
     .tools = true,
     .tabs = true,
     .status = true,
     .scrollbar = true,
     .line_numbers = true,
     .ruler = true,
     .underline = true,
     .marks = true,
     .fine_ruler = true,
     .light = classic_light_theme,
     .dark = classic_dark_theme},
    {.screen = Screen::Bare, .id = "bare", .title = "本文だけ"},
}};
static_assert([] {
    for (std::size_t i = 0; i < kScreens.size(); ++i)
        if (std::to_underlying(kScreens[i].screen) != i) return false;
    return true;
}());

} // namespace

std::span<const ScreenView> screens() noexcept { return kScreens; }
const ScreenView& info(Screen screen) noexcept { return kScreens[std::to_underlying(screen)]; }

std::optional<Screen> find_screen(std::string_view id) noexcept {
    const auto found = std::ranges::find(kScreens, id, &ScreenView::id);
    return found == kScreens.end() ? std::nullopt : std::optional(found->screen);
}

} // namespace velox::settings
