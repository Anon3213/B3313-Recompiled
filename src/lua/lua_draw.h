// What Lua mods draw (sm64coopdx's djui_hud_* calls), as display lists the game's own list calls.
//
// sm64coopdx draws through the PC port's renderer. Here whatever is drawn must be in the display list the game sends
// for the frame, whose pool has little room to spare (Extended Multiplayer counts its text against it), so the commands
// are written into memory of this program's own past the console's 8 MB, which the renderer reads as it reads the
// console's, and the game's list is given one command for each stretch of them: a call. Text is drawn in a font
// of filled rectangles (tools/gen_lua_font.py), which needs no texture and is sharp at any size.

#ifndef B3313_LUA_DRAW_H
#define B3313_LUA_DRAW_H

#include <cstdint>
#include <string_view>

namespace a2ae_lua::draw {
    // The console's memory this module keeps its lists in: two frames' worth, as the renderer may still be reading
    // the last frame's while the game builds the next.
    constexpr uint32_t memory_begin = 0x80A10000;
    constexpr uint32_t memory_end = 0x80A50000;

    // The screen drawn on, in the game's pixels, from its upper left corner.
    constexpr float screen_width = 320;
    constexpr float screen_height = 240;

    // The font's glyphs are drawn in a box this many of its pixels high, capitals 8 of them.
    constexpr float font_height = 10;

    struct Color {
        uint8_t r, g, b, a;
    };

    // A new frame: what is drawn from here on is this frame's.
    void begin_frame(uint8_t* rdram);

    // A filled rectangle, cut to the screen.
    void rect(float x, float y, float width, float height, Color color);

    // Text with its upper left corner at (x, y), each of the font's pixels `pixel` of the screen's wide and high.
    // Characters the font has none for are drawn as `?`.
    void text(std::string_view text, float x, float y, float pixel, Color color);
    float text_width(std::string_view text, float pixel);

    // One of the game's own square pictures of 16-bit colour, 8 or 16 pixels a side, at the address the game's
    // display lists name it by, drawn over the rectangle given and tinted by the colour. Nothing is drawn of one that
    // would not be whole on the screen.
    void texture(uint32_t image, int side, float x, float y, float width, float height, Color color);

    // Ends what was drawn since the last call as a display list and gives its address, 0 if nothing was drawn or
    // the frame's memory is full.
    uint32_t finish_list();
} // namespace a2ae_lua::draw

#endif
