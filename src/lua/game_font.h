// The game's own dialog font, read at run time out of the player's Super Mario 64 (USA) ROM, so the game can draw chat
// text in it.
//
// The font's pictures are the game's, so none of them may be kept in this repository or its releases: they are read out
// of the ROM the player already has, as the recompiled game itself is, each time the program starts. The ROM holds
// glyphs for only some of ASCII; for the rest (# $ * / ; < = > @ [ \ ] ^ _ ` { | } and the like) this module carries
// glyphs drawn by hand for this project, in the font's own style.

#ifndef B3313_LUA_GAME_FONT_H
#define B3313_LUA_GAME_FONT_H

#include <cstdint>
#include <string>
#include <vector>

namespace a2ae_lua::game_font {
    // A glyph's cell, in the font's own pixels: 8 across, 16 down, capitals on rows 3 to 12 (the baseline is under row
    // 12), small letters' bodies on rows 7 to 12, tails on rows 13 and 14.
    constexpr int cell_width = 8;
    constexpr int cell_height = 16;

    struct Glyph {
        uint8_t advance;    // how far the pen moves after it, in the font's pixels
        uint8_t ink[16][8]; // how much of each pixel is inked, 0 to 255, by row then column
    };

    // Reads the font from the Super Mario 64 (USA) ROM at `path`, in any of the three byte orders. False, with `why`
    // in a player's words, if the file cannot be read or is not that ROM.
    bool load(const std::string& path, std::string& why);
    bool loaded();

    // The glyph of a printable ASCII character (32 to 126); any other character gives '?'s. Only after `load`
    // succeeded.
    const Glyph& glyph(char c);

    // The hand the game's file select points with, open or closed: 32 by 32 texels of RGBA 5551, or none where the ROM
    // was not read.
    constexpr int hand_side = 32;
    const std::vector<uint16_t>& hand(bool closed);
} // namespace a2ae_lua::game_font

#endif
