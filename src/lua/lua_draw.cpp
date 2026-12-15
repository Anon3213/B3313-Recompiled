// Lua mods' drawing (lua_draw.h): Fast3D commands written into this program's stretch of the console's memory.

#include "lua_draw.h"

#include "game_font.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>
#include <vector>

namespace {
    // A rectangle of a glyph's pixels, in the font's own pixels from the glyph's upper left.
    struct FontRun {
        uint8_t x, y, width, height;
    };

    struct FontGlyph {
        uint8_t width;
        uint16_t first_run;
        uint8_t runs;
    };

#include "generated/font_data.inc"

    namespace draw = a2ae_lua::draw;

    // The commands, as the game's microcode (Fast3D) and the console's rasterizer take them.
    constexpr uint32_t pipe_sync = 0xE7000000;
    constexpr uint32_t one_cycle[] = { 0xBA001402, 0x00000000 };         // gDPSetCycleType(G_CYC_1CYCLE)
    constexpr uint32_t translucent[] = { 0xB900031D, 0x00504240 };       // gDPSetRenderMode(G_RM_XLU_SURF, ...2)
    constexpr uint32_t combine_primitive[] = { 0xFCFFFFFF, 0xFFFDF6FB }; // the colour set, alone
    constexpr uint32_t combine_modulate[] = { 0xFC119623, 0xFF2FFFFF };  // G_CC_MODULATERGBA_PRIM: a texture, tinted
    constexpr uint32_t combine_coverage[] = { 0xFCFF97FF, 0xFF2DFEFF };  // the colour set, as far as the texture says
    constexpr uint32_t set_prim_color = 0xFA000000;
    constexpr uint32_t fill_rectangle = 0xF6000000;
    constexpr uint32_t end_list = 0xB8000000;
    // What a texture is drawn with, and what the game has them at, for after.
    constexpr uint32_t texture_perspective = 0xBA001301; // gDPSetTexturePersp: none for a flat rectangle
    constexpr uint32_t perspective_on = 0x00080000;
    constexpr uint32_t texture_filter = 0xBA000C02; // gDPSetTextureFilter: each texel as it is, for text's edges
    constexpr uint32_t filter_bilinear = 0x00002000;
    constexpr uint32_t texture_palette[] = { 0xBA000E02, 0x00000000 }; // gDPSetTextureLUT(G_TT_NONE)
    constexpr uint32_t set_texture_image = 0xFD000000;
    constexpr uint32_t set_tile = 0xF5000000;
    constexpr uint32_t format_rgba16 = 0x00100000;      // G_IM_FMT_RGBA, G_IM_SIZ_16b
    constexpr uint32_t format_intensity16 = 0x00900000; // G_IM_FMT_I loaded as 16-bit words, as 4-bit textures are
    constexpr uint32_t format_intensity4 = 0x00800000;  // G_IM_FMT_I, G_IM_SIZ_4b
    constexpr uint32_t load_tile = 7;
    constexpr uint32_t load_sync = 0xE6000000;
    constexpr uint32_t load_block = 0xF3000000;
    constexpr uint32_t set_tile_size = 0xF2000000;
    constexpr uint32_t texture_rectangle = 0xE4000000;
    constexpr uint32_t rectangle_start = 0xB3000000; // G_RDPHALF_2: where in the texture the rectangle begins
    constexpr uint32_t rectangle_steps = 0xB2000000; // G_RDPHALF_CONT: how far in the texture a pixel of it goes
    constexpr uint32_t clamp_edge = 2;
    constexpr uint32_t command_size = 8;
    constexpr uint32_t frame_size = (draw::memory_end - draw::memory_begin) / 2;
    // The most commands one thing drawn takes with a change of modes before it, and the room kept at a frame's end
    // for a list's ending.
    constexpr uint32_t most_for_a_rectangle = 12;
    constexpr uint32_t most_for_a_texture = 20;
    constexpr uint32_t ending_size = 10 * command_size;

    // The renderer's own commands (lib/rt64/include/rt64_extended_gbi.h): one that does nothing on the console turns
    // them on under an opcode the game's microcode has no other use for, and off again; those used set the edges
    // rectangles are measured from, and how far they are moved from there, and what of the window may be drawn on: the
    // game keeps that to its 320 pixels.
    constexpr uint32_t renderer_hook = 0x00525464;
    constexpr uint32_t renderer_opcode = 0x64;
    constexpr uint32_t renderer_on = 0x10000000 | renderer_opcode;
    constexpr uint32_t renderer_off = 0x20000000;
    constexpr uint32_t set_rectangle_edges = renderer_opcode << 24 | 6;
    constexpr uint32_t set_scissor = renderer_opcode << 24 | 5;
    constexpr uint32_t keep_scissor = renderer_opcode << 24 | 0x17;
    constexpr uint32_t restore_scissor = renderer_opcode << 24 | 0x18;
    constexpr uint32_t origin_left = 0;
    constexpr uint32_t origin_right = 0x400;
    constexpr uint32_t origin_none = 0x800; // as the game has them
    constexpr uint32_t commands_for_an_edge = 7;

    // What the list being drawn has the rasterizer set to.
    enum class Mode : uint8_t { None, Fill, Picture };

    uint8_t* memory = nullptr; // the console's memory, as this program holds it
    int frame = 0;
    uint32_t next = 0;       // where the next command goes: commands fill a frame's memory from its start
    uint32_t pictures = 0;   // where the last picture begins: pictures fill it from its end
    uint32_t list_begin = 0; // where the list being drawn began
    Mode list_mode = Mode::None;
    draw::Color list_color{};
    bool list_has_color = false;
    draw::Edge list_edge = draw::Edge::Middle;
    // How many texels of a picture of text there are to a pixel of the game's, each way: as many as the window has
    // pixels to one, or one more.
    int detail = 2;

    void command(uint32_t first, uint32_t second) {
        // A word of the console's is kept here as one of this PC's.
        std::memcpy(memory + (next - 0x80000000U), &first, sizeof first);
        std::memcpy(memory + (next - 0x80000000U) + 4, &second, sizeof second);
        next += command_size;
    }

    bool has_room(uint32_t commands, uint32_t bytes = 0) {
        return memory != nullptr && next + commands * command_size + ending_size + bytes <= pictures;
    }

    uint32_t rgba(draw::Color color) {
        return static_cast<uint32_t>(color.r) << 24 | static_cast<uint32_t>(color.g) << 16 |
               static_cast<uint32_t>(color.b) << 8 | color.a;
    }

    // A place on the screen as the rasterizer counts it: in quarters of a pixel.
    uint32_t quarters(float pixels, float most) {
        return static_cast<uint32_t>(std::lround(std::clamp(pixels, 0.0F, most) * 4));
    }

    const FontGlyph& glyph_of(char c) {
        const int at = static_cast<unsigned char>(c) - font_first;
        return font_glyphs[at >= 0 && at < static_cast<int>(std::size(font_glyphs)) ? at : '?' - font_first];
    }

    void set_edge(draw::Edge edge) {
        // What both of a rectangle's sides are measured from, and the quarters of a pixel they are moved by.
        uint32_t origin = origin_none;
        uint32_t moved = 0;
        if (edge == draw::Edge::Left) {
            origin = origin_left;
        } else if (edge == draw::Edge::Right) {
            origin = origin_right;
            moved = static_cast<uint32_t>(-static_cast<int32_t>(draw::screen_width) * 4) << 16;
        }
        command(renderer_hook, renderer_on);
        if (list_edge == draw::Edge::Middle) {
            command(keep_scissor, 0);
            command(set_scissor, origin_right << 14 | origin_left << 2);
            command(0, static_cast<uint32_t>(draw::screen_height) * 4);
        } else if (edge == draw::Edge::Middle) {
            command(restore_scissor, 0);
        }
        command(set_rectangle_edges, origin << 12 | origin);
        command(moved, moved);
        command(renderer_hook, renderer_off);
        list_edge = edge;
    }

    // Puts back what the game has textures at, after pictures of text.
    void leave_mode() {
        if (list_mode == Mode::Picture) {
            command(texture_perspective, perspective_on);
            command(texture_filter, filter_bilinear);
        }
        list_mode = Mode::None;
        list_has_color = false;
    }

    void enter_mode(Mode mode, draw::Color color) {
        if (list_mode != mode) {
            leave_mode();
            command(pipe_sync, 0);
            command(one_cycle[0], one_cycle[1]);
            if (mode == Mode::Fill) {
                command(combine_primitive[0], combine_primitive[1]);
            } else {
                command(texture_perspective, 0);
                command(texture_filter, 0);
                command(texture_palette[0], texture_palette[1]);
                command(combine_coverage[0], combine_coverage[1]);
            }
            command(translucent[0], translucent[1]);
            list_mode = mode;
        }
        if (!list_has_color || std::memcmp(&color, &list_color, sizeof color) != 0) {
            command(set_prim_color, rgba(color));
            list_color = color;
            list_has_color = true;
        }
    }

    // The console's rule, which the renderer keeps at any size of window: a rectangle is drawn only where it covers
    // the corner of one of the console's pixels, and one that covers none is not drawn at all. So one thinner than a
    // pixel is moved back, by less than a pixel, to where it covers one.
    void cover_a_corner(uint32_t& low, uint32_t& high) {
        if ((low + 3) / 4 * 4 >= high) {
            const uint32_t span = high - low;
            low &= ~3U;
            high = low + span;
        }
    }

    // Text with whole pixels of the game's for the font's: a rectangle for each of a glyph's.
    void text_in_rectangles(std::string_view text, float x, float y, draw::Size pixel, draw::Color color) {
        for (const char c : text) {
            if (c == ' ') {
                x += static_cast<float>(font_space_width) * pixel.x;
                continue;
            }
            const FontGlyph& glyph = glyph_of(c);
            for (int i = 0; i < glyph.runs; i++) {
                const FontRun& run = font_runs[glyph.first_run + i];
                draw::rect(x + static_cast<float>(run.x) * pixel.x, y + static_cast<float>(run.y) * pixel.y,
                           static_cast<float>(run.width) * pixel.x, static_cast<float>(run.height) * pixel.y, color);
            }
            x += static_cast<float>(glyph.width + 1) * pixel.x;
        }
    }

    // A picture of text as it is being made: how much of each texel the text covers, in 256ths.
    struct Coverage {
        int columns;
        int rows;
        std::vector<uint16_t> texels;

        // A rectangle of the text, in texels from the picture's upper left: each texel it lies on gets its share, of
        // `ink` in 256ths where the rectangle is not wholly inked.
        void add(float left, float top, float width, float height, float ink = 1) {
            const float right = left + width;
            const float bottom = top + height;
            for (int row = std::max(0, static_cast<int>(std::floor(top))); row < rows && static_cast<float>(row) < bottom; row++) {
                const float down = std::min(bottom, static_cast<float>(row + 1)) - std::max(top, static_cast<float>(row));
                for (int column = std::max(0, static_cast<int>(std::floor(left))); column < columns && static_cast<float>(column) < right; column++) {
                    const float across = std::min(right, static_cast<float>(column + 1)) - std::max(left, static_cast<float>(column));
                    texels[static_cast<size_t>(row) * columns + column] += static_cast<uint16_t>(across * down * ink * 256);
                }
            }
        }

        // A texel's coverage as one of a 4-bit texture's sixteen levels; a texel past the picture's edge has none.
        uint8_t level(int column, int row) const {
            constexpr int levels = 15;
            if (column >= columns || row >= rows) {
                return 0;
            }
            return static_cast<uint8_t>(std::min(levels, (texels[static_cast<size_t>(row) * columns + column] * levels + 128) / 256));
        }
    };

    // Text of any size, as a picture of it. A stroke thinner than a pixel of the game's would be drawn or not by
    // where it falls (cover_a_corner), so text is drawn into a texture here, finer than the game's pixels and with
    // each texel's share of a stroke, and the texture is put on rectangles that begin and end on whole pixels of the
    // game's, which the renderer draws at the window's own resolution. A texture is as much as the console's texture
    // memory holds, 4096 bytes of 4-bit texels, so a picture is cut into tiles: each 16 of the game's pixels wide,
    // whose rows are then whole 64-bit words as the console loads them, and as high as fits.
    void text_in_pictures(std::string_view text, float x, float y, draw::Size pixel, draw::Color color, draw::Face face) {
        constexpr int tile_width = 16;
        constexpr int texels_in_memory = 8192;
        const bool game_face = face == draw::Face::Game;
        const float cell_height = game_face ? static_cast<float>(a2ae_lua::game_font::cell_height) : draw::font_height;
        const int left = std::max(0, static_cast<int>(std::floor(x)));
        const int top = std::max(0, static_cast<int>(std::floor(y)));
        // A glyph of the game's may ink past its advance, the last one too.
        const float overhang = game_face ? 3 * pixel.x : 0;
        const int right = std::min(static_cast<int>(draw::screen_width), static_cast<int>(std::ceil(x + draw::text_width(text, pixel.x, face) + overhang)));
        const int bottom = std::min(static_cast<int>(draw::screen_height), static_cast<int>(std::ceil(y + cell_height * pixel.y)));
        if (right <= left || bottom <= top) {
            return;
        }
        const auto scale = static_cast<float>(detail);
        static Coverage coverage;
        coverage.columns = (right - left) * detail;
        coverage.rows = (bottom - top) * detail;
        coverage.texels.assign(static_cast<size_t>(coverage.columns) * coverage.rows, 0);
        float pen = x;
        for (const char c : text) {
            if (game_face) {
                // Each inked pixel of the glyph's cell, as much as it is inked.
                const a2ae_lua::game_font::Glyph& glyph = a2ae_lua::game_font::glyph(c);
                for (int row = 0; row < a2ae_lua::game_font::cell_height; row++) {
                    for (int column = 0; column < a2ae_lua::game_font::cell_width; column++) {
                        if (const uint8_t ink = glyph.ink[row][column]; ink != 0) {
                            coverage.add((pen + static_cast<float>(column) * pixel.x - static_cast<float>(left)) * scale,
                                         (y + static_cast<float>(row) * pixel.y - static_cast<float>(top)) * scale,
                                         pixel.x * scale, pixel.y * scale, static_cast<float>(ink) / 255);
                        }
                    }
                }
                pen += static_cast<float>(glyph.advance) * pixel.x;
                continue;
            }
            if (c == ' ') {
                pen += static_cast<float>(font_space_width) * pixel.x;
                continue;
            }
            const FontGlyph& glyph = glyph_of(c);
            for (int i = 0; i < glyph.runs; i++) {
                const FontRun& run = font_runs[glyph.first_run + i];
                coverage.add((pen + static_cast<float>(run.x) * pixel.x - static_cast<float>(left)) * scale,
                             (y + static_cast<float>(run.y) * pixel.y - static_cast<float>(top)) * scale,
                             static_cast<float>(run.width) * pixel.x * scale, static_cast<float>(run.height) * pixel.y * scale);
            }
            pen += static_cast<float>(glyph.width + 1) * pixel.x;
        }

        const int texels_wide = tile_width * detail;
        const int tile_height = std::max(1, texels_in_memory / (texels_wide * detail));
        const auto unsigned_detail = static_cast<uint32_t>(detail);
        for (int tile_top = top; tile_top < bottom; tile_top += tile_height) {
            const int tile_rows = std::min(tile_height, bottom - tile_top) * detail;
            const auto bytes = static_cast<uint32_t>(texels_wide / 2 * tile_rows);
            for (int tile_left = left; tile_left < right; tile_left += tile_width) {
                if (!has_room(most_for_a_texture, bytes)) {
                    return;
                }
                // The tile's texels, two to a byte, the left one in the high four bits. A byte of the console's is
                // kept here at the other end of its word of four.
                const uint32_t image = pictures - bytes;
                bool is_empty = true;
                for (int row = 0; row < tile_rows; row++) {
                    for (int pair = 0; pair < texels_wide / 2; pair++) {
                        const int column = (tile_left - left) * detail + pair * 2;
                        const int picture_row = (tile_top - top) * detail + row;
                        const auto both = static_cast<uint8_t>(coverage.level(column, picture_row) << 4 | coverage.level(column + 1, picture_row));
                        memory[((image - 0x80000000U) + static_cast<uint32_t>(row * (texels_wide / 2) + pair)) ^ 3U] = both;
                        is_empty = is_empty && both == 0;
                    }
                }
                if (is_empty) {
                    continue;
                }
                pictures = image;
                const auto wide = static_cast<uint32_t>(texels_wide);
                const auto high = static_cast<uint32_t>(tile_rows);
                const auto edge = [](int pixels) { return static_cast<uint32_t>(pixels) << 2; };
                enter_mode(Mode::Picture, color);
                command(set_texture_image | format_intensity16, image);
                command(set_tile | format_intensity16, load_tile << 24);
                command(load_sync, 0);
                // As 16-bit words a row of 16 texels to the game's pixel is `detail` 64-bit words.
                command(load_block, load_tile << 24 | ((wide * high + 3) / 4 - 1) << 12 | (2047 + unsigned_detail) / unsigned_detail);
                command(pipe_sync, 0);
                command(set_tile | format_intensity4 | unsigned_detail << 9, clamp_edge << 18 | clamp_edge << 8);
                command(set_tile_size, (wide - 1) << 2 << 12 | (high - 1) << 2);
                command(texture_rectangle | edge(std::min(tile_left + tile_width, right)) << 12 | edge(tile_top + tile_rows / detail),
                        edge(tile_left) << 12 | edge(tile_top));
                command(rectangle_start, 0);
                command(rectangle_steps, (1024 * unsigned_detail) << 16 | (1024 * unsigned_detail));
            }
        }
    }
} // namespace

void a2ae_lua::draw::begin_frame(uint8_t* rdram, int window_height) {
    constexpr int most_detail = 8;
    memory = rdram;
    detail = std::clamp(static_cast<int>(std::ceil(static_cast<float>(window_height) / screen_height)), 1, most_detail);
    frame ^= 1;
    next = memory_begin + static_cast<uint32_t>(frame) * frame_size;
    pictures = next + frame_size;
    list_begin = next;
    list_mode = Mode::None;
    list_has_color = false;
    list_edge = Edge::Middle;
}

void a2ae_lua::draw::measure_from(Edge edge) {
    if (edge != list_edge && has_room(commands_for_an_edge)) {
        set_edge(edge);
    }
}

uint32_t a2ae_lua::draw::colorless(uint32_t image) {
    constexpr uint32_t texels = 16 * 16;
    constexpr uint32_t game_memory_end = 0x80800000U;
    // The game's table of pictures may not be loaded, and an address from it is then anything.
    const bool in_memory = image >= 0x80000000U && image <= game_memory_end - texels * 2;
    if (!in_memory || !has_room(0, texels * 2)) {
        return 0;
    }
    pictures -= texels * 2;
    for (uint32_t at = 0; at < texels * 2; at += 2) {
        uint16_t texel = 0;
        std::memcpy(&texel, memory + (image - 0x80000000U) + at, sizeof texel);
        // The lightest of its channels stands for its colour, so that gold is as light as white.
        const int light = std::max({ texel >> 11 & 31, texel >> 6 & 31, texel >> 1 & 31 });
        texel = static_cast<uint16_t>(light << 11 | light << 6 | light << 1 | (texel & 1));
        std::memcpy(memory + (pictures - 0x80000000U) + at, &texel, sizeof texel);
    }
    return pictures;
}

void a2ae_lua::draw::rect(float x, float y, float width, float height, Color color) {
    uint32_t left = quarters(x, screen_width);
    uint32_t top = quarters(y, screen_height);
    uint32_t right = quarters(x + width, screen_width);
    uint32_t bottom = quarters(y + height, screen_height);
    if (right <= left || bottom <= top || color.a == 0 || !has_room(most_for_a_rectangle)) {
        return;
    }
    cover_a_corner(left, right);
    cover_a_corner(top, bottom);
    enter_mode(Mode::Fill, color);
    command(fill_rectangle | right << 12 | bottom, left << 12 | top);
}

void a2ae_lua::draw::texture(uint32_t image, int side, float x, float y, float width, float height, Color color) {
    // From a whole pixel of the game's, as a rectangle is drawn only from there on (cover_a_corner).
    x = std::floor(x);
    y = std::floor(y);
    const bool on_screen = x >= 0 && y >= 0 && x + width <= screen_width && y + height <= screen_height;
    if ((side != 8 && side != 16) || !on_screen || width < 1 || height < 1 || color.a == 0 || !has_room(most_for_a_texture)) {
        return;
    }
    // The picture is loaded as the game loads its HUD's: as one block of 16-bit texels, whose rows are then told
    // apart by the tile's width.
    const auto texels = static_cast<uint32_t>(side);
    const uint32_t words_a_row = texels * 2 / 8;
    const uint32_t row_step = (2048 + words_a_row - 1) / words_a_row;
    const uint32_t mask = side == 16 ? 4 : 3;
    const uint32_t last = (texels - 1) << 2;
    const auto step = [texels](float pixels) { return static_cast<uint32_t>(std::lround(1024.0F * static_cast<float>(texels) / pixels)) & 0xFFFF; };
    leave_mode();
    command(pipe_sync, 0);
    command(one_cycle[0], one_cycle[1]);
    command(texture_perspective, 0);
    command(combine_modulate[0], combine_modulate[1]);
    command(translucent[0], translucent[1]);
    command(set_prim_color, rgba(color));
    command(set_texture_image | format_rgba16, image);
    command(set_tile | format_rgba16, load_tile << 24);
    command(load_sync, 0);
    command(load_block, load_tile << 24 | (texels * texels - 1) << 12 | row_step);
    command(pipe_sync, 0);
    command(set_tile | format_rgba16 | words_a_row << 9, clamp_edge << 18 | mask << 14 | clamp_edge << 8 | mask << 4);
    command(set_tile_size, last << 12 | last);
    command(texture_rectangle | quarters(x + width, screen_width) << 12 | quarters(y + height, screen_height),
            quarters(x, screen_width) << 12 | quarters(y, screen_height));
    command(rectangle_start, 0);
    command(rectangle_steps, step(width) << 16 | step(height));
    command(texture_perspective, perspective_on);
}

bool a2ae_lua::draw::has_game_face() {
    return game_font::loaded();
}

float a2ae_lua::draw::text_width(std::string_view text, float pixel, Face face) {
    float width = 0;
    const bool game_face = face == Face::Game && game_font::loaded();
    for (const char c : text) {
        if (game_face) {
            width += static_cast<float>(game_font::glyph(c).advance) * pixel;
        } else {
            width += static_cast<float>(c == ' ' ? font_space_width : glyph_of(c).width + 1) * pixel;
        }
    }
    return width;
}

void a2ae_lua::draw::text(std::string_view text, float x, float y, Size pixel, Color color, Face face) {
    if (text.empty() || color.a == 0 || memory == nullptr) {
        return;
    }
    if (face == Face::Game && game_font::loaded()) {
        text_in_pictures(text, x, y, pixel, color, Face::Game);
        return;
    }
    const auto is_whole = [](float number) { return number >= 1 && number == std::floor(number); };
    if (is_whole(pixel.x) && is_whole(pixel.y) && is_whole(x + 1) && is_whole(y + 1)) {
        text_in_rectangles(text, x, y, pixel, color);
    } else {
        text_in_pictures(text, x, y, pixel, color, Face::Mods);
    }
}

size_t a2ae_lua::draw::color_mark(std::string_view text, Color& color, bool& is_reset) {
    constexpr size_t longest = 8;
    is_reset = false;
    if (text.size() < 3 || text[0] != '\\' || text[1] != '#') {
        return 0;
    }
    const size_t end = text.find('\\', 2);
    if (end == std::string_view::npos || end - 2 > longest) {
        return 0;
    }
    uint32_t value = 0;
    for (const char digit : text.substr(2, end - 2)) {
        if (std::isxdigit(static_cast<unsigned char>(digit)) == 0) {
            return 0;
        }
        value = value * 16 + static_cast<uint32_t>(std::isdigit(static_cast<unsigned char>(digit)) != 0 ? digit - '0' : (digit | 0x20) - 'a' + 10);
    }
    const auto wide = [value](int shift) { return static_cast<uint8_t>(value >> shift); };
    const auto narrow = [value](int shift) { return static_cast<uint8_t>((value >> shift & 0xF) * 17); };
    switch (end - 2) {
    case 0: is_reset = true; break;
    case 3: color = { narrow(8), narrow(4), narrow(0), 255 }; break;
    case 4: color = { narrow(12), narrow(8), narrow(4), narrow(0) }; break;
    case 6: color = { wide(16), wide(8), wide(0), 255 }; break;
    case 8: color = { wide(24), wide(16), wide(8), wide(0) }; break;
    default: return 0;
    }
    return end + 1;
}

std::string a2ae_lua::draw::unmarked(std::string_view text) {
    std::string plain;
    for (size_t at = 0; at < text.size();) {
        Color ignored{};
        bool is_reset = false;
        if (const size_t mark = color_mark(text.substr(at), ignored, is_reset); mark != 0) {
            at += mark;
        } else {
            plain.push_back(text[at++]);
        }
    }
    return plain;
}

float a2ae_lua::draw::marked_text(std::string_view text, float x, float y, Size pixel, Color color, float opacity, Face face) {
    const auto faded = [opacity](Color solid) {
        solid.a = static_cast<uint8_t>(std::clamp(static_cast<float>(solid.a) * opacity, 0.0F, 255.0F));
        return solid;
    };
    Color now = color;
    size_t run_begin = 0;
    const auto draw_run = [&](size_t run_end) {
        const std::string_view run = text.substr(run_begin, run_end - run_begin);
        draw::text(run, x, y, pixel, faded(now), face);
        x += text_width(run, pixel.x, face);
    };
    for (size_t at = 0; at < text.size();) {
        Color marked = now;
        bool is_reset = false;
        if (const size_t mark = color_mark(text.substr(at), marked, is_reset); mark != 0) {
            draw_run(at);
            now = is_reset ? color : marked;
            at += mark;
            run_begin = at;
        } else {
            at++;
        }
    }
    draw_run(text.size());
    return x;
}

uint32_t a2ae_lua::draw::finish_list() {
    if (memory == nullptr || next == list_begin) {
        return 0;
    }
    leave_mode();
    if (list_edge != Edge::Middle) {
        set_edge(Edge::Middle);
    }
    command(pipe_sync, 0);
    command(end_list, 0);
    const uint32_t list = list_begin;
    list_begin = next;
    return list;
}
