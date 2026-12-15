// The game's dialog font as a TrueType font, for the menu, whose text recompui draws only from font files.
//
// It is made in memory from the pictures game_font.h read out of the player's ROM, each time the program starts, and is
// never written to the disk: the letters are the game's, and no copy of them may be kept in this repository, its
// releases or the player's folders.

#ifndef B3313_LUA_MENU_FONT_H
#define B3313_LUA_MENU_FONT_H

#include <cstdint>
#include <vector>

namespace a2ae_lua::menu_font {
    constexpr const char* family = "B3313 Dialog";

    // The font file's bytes. Only after game_font::load succeeded. An em is the glyphs' cell of 16 of their pixels, so
    // text of a size is as high as sm64coopdx's of the same.
    std::vector<uint8_t> make();
} // namespace a2ae_lua::menu_font

#endif
