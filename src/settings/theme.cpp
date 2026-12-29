// Domain: settings
#include "velox/settings/theme.h"

#include <array>
#include <charconv>

namespace velox::settings {
namespace {

constexpr Theme kLight{
    .background = {255, 255, 255},
    .foreground = {31, 35, 40},
    .muted = {128, 134, 142},
    .current_line = {244, 246, 248},
    .active_number = {48, 54, 61},
    .selection = {179, 215, 255},
    .caret = {20, 24, 28},
    .match = {255, 233, 153},
    .current_match = {255, 179, 71},
    .ruler = {228, 231, 235},
    .scrollbar = {120, 128, 138, 110},
    .composition = {9, 105, 218},
    .panel = {240, 242, 245},
    .panel_border = {208, 213, 219},
    .field = {255, 255, 255},
    .accent = {9, 105, 218},
    .good = {26, 127, 55},
    .warning = {154, 103, 0},
    .bad = {207, 34, 46},
    .comment = {91, 107, 122},
    .keyword = {130, 80, 223},
    .type = {10, 108, 116},
    .function = {5, 80, 174},
    .string = {10, 110, 49},
    .number = {168, 70, 10},
    .constant = {149, 56, 0},
    .preprocessor = {160, 49, 143},
    .property = {122, 82, 0},
    .name_space = {87, 96, 106},
};
constexpr Theme kDark{
    .background = {24, 27, 32},
    .foreground = {220, 224, 230},
    .muted = {112, 120, 131},
    .current_line = {32, 36, 43},
    .active_number = {190, 197, 206},
    .selection = {44, 82, 130},
    .caret = {238, 241, 245},
    .match = {92, 78, 28},
    .current_match = {158, 98, 20},
    .ruler = {45, 50, 58},
    .scrollbar = {150, 158, 170, 90},
    .composition = {110, 170, 255},
    .panel = {31, 35, 41},
    .panel_border = {54, 60, 70},
    .field = {20, 23, 27},
    .accent = {88, 152, 240},
    .good = {87, 171, 90},
    .warning = {218, 170, 63},
    .bad = {240, 98, 98},
    .comment = {127, 139, 153},
    .keyword = {199, 146, 234},
    .type = {92, 207, 230},
    .function = {130, 170, 255},
    .string = {165, 214, 138},
    .number = {247, 163, 107},
    .constant = {255, 184, 112},
    .preprocessor = {224, 123, 196},
    .property = {217, 197, 139},
    .name_space = {159, 176, 195},
};
constexpr Theme kClassicLight{
    .background = {255, 252, 243},
    .foreground = {0, 0, 0},
    .muted = {122, 128, 136},
    .current_line = {247, 242, 226},
    .active_number = {0, 0, 0},
    .selection = {173, 206, 245},
    .caret = {0, 0, 0},
    .match = {255, 236, 128},
    .current_match = {255, 184, 77},
    .ruler = {176, 176, 170},
    .scrollbar = {110, 116, 124, 130},
    .composition = {0, 84, 190},
    .panel = {240, 240, 240},
    .panel_border = {190, 190, 190},
    .field = {255, 255, 255},
    .accent = {0, 98, 190},
    .good = {16, 124, 16},
    .warning = {157, 93, 0},
    .bad = {196, 43, 28},
    .comment = {0, 120, 40},
    .keyword = {0, 0, 200},
    .type = {0, 0, 200},
    .function = {0, 0, 0},
    .string = {150, 40, 90},
    .number = {170, 60, 0},
    .constant = {0, 0, 200},
    .preprocessor = {120, 70, 0},
    .property = {0, 0, 0},
    .name_space = {0, 0, 0},
};
constexpr Theme kClassicDark{
    .background = {30, 30, 28},
    .foreground = {225, 224, 216},
    .muted = {132, 132, 124},
    .current_line = {42, 42, 38},
    .active_number = {240, 239, 230},
    .selection = {52, 88, 132},
    .caret = {245, 245, 240},
    .match = {96, 84, 30},
    .current_match = {160, 100, 22},
    .ruler = {92, 92, 86},
    .scrollbar = {160, 160, 152, 100},
    .composition = {120, 175, 255},
    .panel = {45, 45, 45},
    .panel_border = {78, 78, 78},
    .field = {30, 30, 30},
    .accent = {92, 160, 235},
    .good = {110, 185, 110},
    .warning = {222, 176, 80},
    .bad = {244, 112, 103},
    .comment = {118, 178, 118},
    .keyword = {128, 170, 255},
    .type = {128, 170, 255},
    .function = {225, 224, 216},
    .string = {230, 150, 170},
    .number = {240, 170, 120},
    .constant = {128, 170, 255},
    .preprocessor = {214, 180, 120},
    .property = {225, 224, 216},
    .name_space = {225, 224, 216},
};
constexpr std::array kEntries{
    ThemeEntryView{"background", &Theme::background},
    ThemeEntryView{"foreground", &Theme::foreground},
    ThemeEntryView{"muted", &Theme::muted},
    ThemeEntryView{"current_line", &Theme::current_line},
    ThemeEntryView{"active_number", &Theme::active_number},
    ThemeEntryView{"selection", &Theme::selection},
    ThemeEntryView{"caret", &Theme::caret},
    ThemeEntryView{"match", &Theme::match},
    ThemeEntryView{"current_match", &Theme::current_match},
    ThemeEntryView{"ruler", &Theme::ruler},
    ThemeEntryView{"scrollbar", &Theme::scrollbar},
    ThemeEntryView{"composition", &Theme::composition},
    ThemeEntryView{"panel", &Theme::panel},
    ThemeEntryView{"panel_border", &Theme::panel_border},
    ThemeEntryView{"field", &Theme::field},
    ThemeEntryView{"accent", &Theme::accent},
    ThemeEntryView{"good", &Theme::good},
    ThemeEntryView{"warning", &Theme::warning},
    ThemeEntryView{"bad", &Theme::bad},
    ThemeEntryView{"comment", &Theme::comment},
    ThemeEntryView{"keyword", &Theme::keyword},
    ThemeEntryView{"type", &Theme::type},
    ThemeEntryView{"function", &Theme::function},
    ThemeEntryView{"string", &Theme::string},
    ThemeEntryView{"number", &Theme::number},
    ThemeEntryView{"constant", &Theme::constant},
    ThemeEntryView{"preprocessor", &Theme::preprocessor},
    ThemeEntryView{"property", &Theme::property},
    ThemeEntryView{"namespace", &Theme::name_space},
};

} // namespace

const Theme& light_theme() noexcept { return kLight; }
const Theme& dark_theme() noexcept { return kDark; }
const Theme& classic_light_theme() noexcept { return kClassicLight; }
const Theme& classic_dark_theme() noexcept { return kClassicDark; }
std::span<const ThemeEntryView> theme_entries() noexcept { return kEntries; }

scene::Color color_of(const Theme& theme, syntax::Role role) noexcept {
    using enum syntax::Role;
    switch (role) {
        case Plain: return theme.foreground;
        case Comment: return theme.comment;
        case Keyword: return theme.keyword;
        case Type: return theme.type;
        case Function: return theme.function;
        case String: return theme.string;
        case Number: return theme.number;
        case Constant: return theme.constant;
        case Preprocessor: return theme.preprocessor;
        case Property: return theme.property;
        case Namespace: return theme.name_space;
    }
    return theme.foreground;
}

std::string_view to_string(ColorError /*error*/) noexcept {
    return "色は #RRGGBB か #RRGGBBAA で書きます";
}

std::expected<scene::Color, ColorError> parse_color(std::string_view text) noexcept {
    if ((text.size() != 7 && text.size() != 9) || text.front() != '#')
        return std::unexpected(ColorError::NotHex);
    std::array<std::uint8_t, 4> channels{0, 0, 0, 255};
    for (std::size_t i = 1; i < text.size(); i += 2) {
        const auto part = text.substr(i, 2);
        const auto [end, error] =
            std::from_chars(part.data(), part.data() + part.size(), channels[i / 2], 16);
        if (error != std::errc{} || end != part.data() + part.size())
            return std::unexpected(ColorError::NotHex);
    }
    return scene::Color{channels[0], channels[1], channels[2], channels[3]};
}

} // namespace velox::settings
