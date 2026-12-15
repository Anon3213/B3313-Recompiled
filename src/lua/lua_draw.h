// What Lua mods draw (sm64coopdx's djui_hud_* calls), as display lists the game's own list calls.
//
// sm64coopdx draws through the PC port's renderer. Here whatever is drawn must be in the display list the game sends
// for the frame, whose pool has little room to spare (Extended Multiplayer counts its text against it), so the commands
// are written into memory of this program's own past the console's 8 MB, which the renderer reads as it reads the
// console's, and the game's list is given one command for each stretch of them: a call. Mods' text is drawn in a font
// of this program's (tools/gen_lua_font.py), whose glyphs are rectangles: where one of the font's pixels is a whole
// number of the game's they are drawn as such, and text of any other size is drawn as a picture of it, made here at
// the window's fineness. The chat and the popups are drawn in the game's own dialog font (Face::Game), always as a
// picture.

#ifndef B3313_LUA_DRAW_H
#define B3313_LUA_DRAW_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace a2ae_lua::draw {
    // The console's memory this module keeps its lists and its pictures of text in: two frames' worth, as the
    // renderer may still be reading the last frame's while the game builds the next.
    constexpr uint32_t memory_begin = 0x80A10000;
    constexpr uint32_t memory_end = 0x80E10000;

    // The screen drawn on, in the game's pixels, from its upper left corner.
    constexpr float screen_width = 320;
    constexpr float screen_height = 240;

    // The font's glyphs are drawn in a box this many of its pixels high, capitals 8 of them; most are 5 wide, and
    // one of its pixels is left between two.
    constexpr float font_height = 10;
    constexpr float font_capital_height = 8;
    constexpr float font_usual_advance = 6;

    struct Color {
        uint8_t r, g, b, a;
    };

    // The letters text is drawn in: the font of the mods' own drawing (tools/gen_lua_font.py), or the game's dialog
    // font read from the player's ROM (game_font.h), which the chat and the popups are drawn in as sm64coopdx draws its
    // own in a font made after it. The game's has a cell of 8 by 16 of its pixels and is drawn only as pictures; where
    // it was not read, the mods' font stands in for it.
    enum class Face : uint8_t { Mods, Game };

    // Whether the game's font was read, so that text asked for in it is drawn in it.
    bool has_game_face();

    // How large one of the font's pixels is drawn, across and down: sm64coopdx's fonts are narrower for their height
    // than this one, so text that is to be as wide and as high as theirs has two sizes.
    struct Size {
        float x, y;
    };

    // A new frame: what is drawn from here on is this frame's. The window's height in its own pixels says how fine
    // the pictures of text are to be.
    void begin_frame(uint8_t* rdram, int window_height);

    // Which of the window's edges what is drawn from here on is measured from: the screen's 320 pixels lie in a wide
    // window's middle, unless their left is put at its left edge or their right at its right one. Each list ends and
    // the next begins in the middle.
    enum class Edge : uint8_t { Middle, Left, Right };
    void measure_from(Edge edge);

    // A filled rectangle, cut to the screen.
    void rect(float x, float y, float width, float height, Color color);

    // Text with its upper left corner at (x, y), of any size. Characters the font has none for are drawn as `?`.
    void text(std::string_view text, float x, float y, Size pixel, Color color, Face face = Face::Mods);
    float text_width(std::string_view text, float pixel, Face face = Face::Mods);

    // sm64coopdx's colour mark at the text's start, if there is one: \#rgb\, \#rgba\, \#rrggbb\ or \#rrggbbaa\ for
    // a colour, \#\ for the colour the text began in. Gives how long the mark is, 0 for none, and for a colour
    // sets it.
    size_t color_mark(std::string_view text, Color& color, bool& is_reset);

    // The text without its colour marks, as it is measured.
    std::string unmarked(std::string_view text);

    // Text as `text` draws it, with its colour marks obeyed and every colour's alpha scaled by `opacity`. Gives where
    // the text ends, across.
    float marked_text(std::string_view text, float x, float y, Size pixel, Color color, float opacity = 1, Face face = Face::Mods);

    // One of the game's own square pictures of 16-bit colour, 8 or 16 pixels a side, at the address the game's
    // display lists name it by, drawn over the rectangle given and tinted by the colour. Nothing is drawn of one that
    // would not be whole on the screen.
    void texture(uint32_t image, int side, float x, float y, float width, float height, Color color);

    // A copy of one of the game's pictures 16 pixels a side, at its address in the console's memory, with its light and
    // dark but no colour of its own, so that a tint shows as it is. Good for this frame; 0 if the memory is full.
    uint32_t colorless(uint32_t image);

    // Ends what was drawn since the last call as a display list and gives its address, 0 if nothing was drawn or
    // the frame's memory is full.
    uint32_t finish_list();
} // namespace a2ae_lua::draw

#endif
