// Domain: ui
#include "velox/ui/icons.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace velox::ui {
namespace {

// '#' は文字の色、'o' は強調の色、'-' は控えめな色、'.' は紙の色。
using Art = std::array<std::string_view, 16>;
constexpr std::array kArt{
    Art{"                ", "  ########      ", "  #.....###     ", "  #.....#.##    ",
        "  #.....####    ", "  #........#    ", "  #........#    ", "  #........#    ",
        "  #........#  o ", "  #........#  o ", "  #......# ooooo", "  #......#   o  ",
        "  #........#  o ", "  ##########    ", "                ", "                "},
    Art{"                ", "                ", "  #####         ", " #ooooo######   ",
        " #oooooooooo#   ", " #ooo###########", " #oo#..........#", " #oo#.........# ",
        " #o#..........# ", " #o#.........#  ", " ##..........#  ", " ##.........#   ",
        " ############   ", "                ", "                ", "                "},
    Art{"                ", "      ####      ", "      #oo#      ", "      #oo#      ",
        "      #oo#      ", "   ####oo####   ", "    #oooooo#    ", "     #oooo#     ",
        "      #oo#      ", "  #    ##    #  ", "  #          #  ", "  #          #  ",
        "  ############  ", "  ############  ", "                ", "                "},
    Art{"                ", "                ", "     #          ", "    ##          ",
        "   #########    ", "  ###########   ", "   ##########   ", "    ##     ###  ",
        "     #      ##  ", "            ##  ", "            ##  ", "           ##   ",
        "      ######    ", "      ####      ", "                ", "                "},
    Art{"                ", "                ", "          #     ", "          ##    ",
        "    #########   ", "   ###########  ", "   ##########   ", "  ###     ##    ",
        "  ##      #     ", "  ##            ", "  ##            ", "   ##           ",
        "    ######      ", "      ####      ", "                ", "                "},
    Art{"                ", "   #        #   ", "   ##      ##   ", "    ##    ##    ",
        "     ##  ##     ", "      ####      ", "       ##       ", "      ####      ",
        "    oo#  #oo    ", "   o  o  o  o   ", "  o   o  o   o  ", "  o   o  o   o  ",
        "   ooo    ooo   ", "                ", "                ", "                "},
    Art{"                ", " ########       ", " #......#       ", " #......#       ",
        " #..########    ", " #..#......##   ", " #..#......###  ", " #..#........#  ",
        " ####........#  ", "    #.oooooo.#  ", "    #........#  ", "    #.oooooo.#  ",
        "    #........#  ", "    ##########  ", "                ", "                "},
    Art{"                ", "      ####      ", "  ####oooo####  ", "  #--oooooo--#  ",
        "  #----------#  ", "  #-########-#  ", "  #-#......#-#  ", "  #-#.oooo.#-#  ",
        "  #-#......#-#  ", "  #-#.oooo.#-#  ", "  #-#......#-#  ", "  #-########-#  ",
        "  ############  ", "                ", "                ", "                "},
    Art{"                ", "     #####      ", "   ##.....##    ", "   #.......#    ",
        "  #.........#   ", "  #.........#   ", "  #.........#   ", "   #.......#    ",
        "   ##.....##    ", "     #######    ", "          ooo   ", "           ooo  ",
        "            ooo ", "             oo ", "                ", "                "},
    Art{"                ", "                ", "       oo       ", "      oooo      ",
        "     oooooo     ", "    oooooooo    ", "   oooooooooo   ", "  oooooooooooo  ",
        "                ", "     ######     ", "                ", "     ######     ",
        "                ", "                ", "                ", "                "},
    Art{"                ", "                ", "                ", "                ",
        "     ######     ", "                ", "     ######     ", "                ",
        "  oooooooooooo  ", "   oooooooooo   ", "    oooooooo    ", "     oooooo     ",
        "      oooo      ", "       oo       ", "                ", "                "},
    Art{"                ", " ######         ", " #....#         ", " #....#   ##    ",
        " #....#    ##   ", " ###### ######  ", "           ##   ", "    ##    ##    ",
        "   ##           ", "  ###### oooooo ", "   ##    o....o ", "    ##   o....o ",
        "         o....o ", "         oooooo ", "                ", "                "},
    Art{"                ", "  ####          ", " #----#####     ", " #--------#     ",
        " #--#####-#     ", " #-#.....##     ", " ##.......#     ", " ##.......#     ",
        " ##.......#     ", " #-#.....#      ", " ########oo     ", "         ooo    ",
        "          ooo   ", "           oo   ", "                ", "                "},
    Art{"                ", " ####           ", " ####  ######## ", " ####           ",
        "  #             ", "  #  ooo        ", "  ###ooo ###### ", "  #  ooo        ",
        "  #             ", "  #  ooo        ", "  ###ooo ###### ", "     ooo        ",
        "                ", "                ", "                ", "                "},
    Art{"                ", "                ", "  ############  ", "                ",
        "                ", "  #########oo   ", "             o  ", "             o  ",
        "        o   o   ", "  ###  ooooo    ", "        o       ", "                ",
        "  #######       ", "                ", "                ", "                "},
    Art{"                ", "      ####      ", "    ##..####    ", "   #....#####   ",
        "  #.....######  ", "  #.....######  ", " #......####### ", " #......####### ",
        " #......####### ", " #......####### ", "  #.....######  ", "  #.....######  ",
        "   #....#####   ", "    ##..####    ", "      ####      ", "                "},
    Art{"                ", "                ", "  oo  ########  ", "  oo  ########  ",
        "                ", "                ", "  oo  ########  ", "  oo  ########  ",
        "                ", "                ", "  oo  ########  ", "  oo  ########  ",
        "                ", "                ", "                ", "                "},
};
static_assert(kArt.size() == std::to_underlying(Icon::Commands) + 1);
static_assert([] {
    for (const auto& art : kArt)
        for (const auto row : art)
            if (row.size() != art.size()) return false;
    return true;
}());

} // namespace

void draw_icon(tela::Drawing& drawing, Icon icon, float x, float y, const settings::Theme& theme) {
    const auto color_of = [&](char mark) {
        const auto c = mark == '#'   ? theme.foreground
                       : mark == 'o' ? theme.accent
                       : mark == '-' ? theme.muted
                                     : theme.field;
        return tela::Color{c.r, c.g, c.b, c.a};
    };
    const auto& art = kArt[std::to_underlying(icon)];
    for (std::size_t row = 0; row < art.size(); ++row) {
        const auto line = art[row];
        // 同じ色が続く所は 1 つの四角にまとめる。
        for (std::size_t from = 0; from < line.size();) {
            const std::size_t to = std::min(line.find_first_not_of(line[from], from), line.size());
            if (line[from] != ' ')
                drawing.rectangle({x + static_cast<float>(from), y + static_cast<float>(row),
                                   static_cast<float>(to - from), 1},
                                  color_of(line[from]));
            from = to;
        }
    }
}

} // namespace velox::ui
