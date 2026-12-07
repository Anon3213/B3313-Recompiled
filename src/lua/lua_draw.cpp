// Lua mods' drawing (lua_draw.h): Fast3D commands written into this program's stretch of the console's memory.

#include "lua_draw.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace {
    struct FontRun {
        uint8_t x, y, length;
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
    constexpr uint32_t one_cycle[] = { 0xBA001402, 0x00000000 };       // gDPSetCycleType(G_CYC_1CYCLE)
    constexpr uint32_t combine_primitive[] = { 0xFCFFFFFF, 0xFFFDF6FB }; // gDPSetCombineMode(G_CC_PRIMITIVE, ...)
    constexpr uint32_t translucent[] = { 0xB900031D, 0x00504240 };     // gDPSetRenderMode(G_RM_XLU_SURF, ...2)
    constexpr uint32_t set_prim_color = 0xFA000000;
    constexpr uint32_t perspective[] = { 0xBA001301, 0x00080000 };   // gDPSetTexturePersp(G_TP_PERSP), as the game has it
    constexpr uint32_t combine_modulate[] = { 0xFC119623, 0xFF2FFFFF }; // G_CC_MODULATERGBA_PRIM: the texture, tinted
    constexpr uint32_t set_texture_image = 0xFD100000;                // gDPSetTextureImage(G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, ...)
    constexpr uint32_t set_tile = 0xF5100000;                         // gDPSetTile(G_IM_FMT_RGBA, G_IM_SIZ_16b, ...)
    constexpr uint32_t load_tile = 7;
    constexpr uint32_t load_sync = 0xE6000000;
    constexpr uint32_t load_block = 0xF3000000;
    constexpr uint32_t set_tile_size = 0xF2000000;
    constexpr uint32_t texture_rectangle = 0xE4000000;
    constexpr uint32_t rectangle_start = 0xB3000000; // G_RDPHALF_2: where in the texture the rectangle begins
    constexpr uint32_t rectangle_steps = 0xB2000000; // G_RDPHALF_CONT: how far in the texture a pixel of it goes
    constexpr uint32_t most_for_a_texture = 17;
    constexpr uint32_t fill_rectangle = 0xF6000000;
    constexpr uint32_t end_list = 0xB8000000;
    constexpr uint32_t command_size = 8;
    constexpr uint32_t frame_size = (draw::memory_end - draw::memory_begin) / 2;
    // A rectangle is at most its modes, its colour and itself; room is kept at a frame's end for a list's ending.
    constexpr uint32_t most_for_a_rectangle = 6;
    constexpr uint32_t ending_size = 2 * command_size;

    uint8_t* memory = nullptr; // the console's memory, as this program holds it
    int frame = 0;
    uint32_t next = 0;       // where the next command goes
    uint32_t list_begin = 0; // where the list being drawn began
    uint32_t frame_end = 0;
    bool list_has_modes = false;
    draw::Color list_color{};
    bool list_has_color = false;

    void command(uint32_t first, uint32_t second) {
        // A word of the console's is kept here as one of this PC's.
        std::memcpy(memory + (next - 0x80000000U), &first, sizeof first);
        std::memcpy(memory + (next - 0x80000000U) + 4, &second, sizeof second);
        next += command_size;
    }

    bool has_room(uint32_t commands = most_for_a_rectangle) {
        return memory != nullptr && next + commands * command_size + ending_size <= frame_end;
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
} // namespace

void a2ae_lua::draw::begin_frame(uint8_t* rdram) {
    memory = rdram;
    frame ^= 1;
    next = memory_begin + static_cast<uint32_t>(frame) * frame_size;
    frame_end = next + frame_size;
    list_begin = next;
    list_has_modes = false;
    list_has_color = false;
}

void a2ae_lua::draw::rect(float x, float y, float width, float height, Color color) {
    const uint32_t left = quarters(x, screen_width);
    const uint32_t top = quarters(y, screen_height);
    const uint32_t right = quarters(x + width, screen_width);
    const uint32_t bottom = quarters(y + height, screen_height);
    if (right <= left || bottom <= top || color.a == 0 || !has_room()) {
        return;
    }
    if (!list_has_modes) {
        command(pipe_sync, 0);
        command(one_cycle[0], one_cycle[1]);
        command(combine_primitive[0], combine_primitive[1]);
        command(translucent[0], translucent[1]);
        list_has_modes = true;
    }
    if (!list_has_color || std::memcmp(&color, &list_color, sizeof color) != 0) {
        command(set_prim_color, rgba(color));
        list_color = color;
        list_has_color = true;
    }
    command(fill_rectangle | right << 12 | bottom, left << 12 | top);
}

void a2ae_lua::draw::texture(uint32_t image, int side, float x, float y, float width, float height, Color color) {
    const bool on_screen = x >= 0 && y >= 0 && x + width <= screen_width && y + height <= screen_height;
    if ((side != 8 && side != 16) || !on_screen || width < 0.25F || height < 0.25F || color.a == 0 ||
        !has_room(most_for_a_texture)) {
        return;
    }
    // The picture is loaded as the game loads its HUD's: as one block of 16-bit texels, whose rows are then told
    // apart by the tile's width.
    const auto texels = static_cast<uint32_t>(side);
    const uint32_t words_a_row = texels * 2 / 8;
    const uint32_t row_step = (2048 + words_a_row - 1) / words_a_row;
    const uint32_t mask = side == 16 ? 4 : 3;
    constexpr uint32_t clamp_edge = 2;
    const uint32_t last = (texels - 1) << 2;
    const auto step = [texels](float pixels) { return static_cast<uint32_t>(std::lround(1024.0F * static_cast<float>(texels) / pixels)) & 0xFFFF; };
    command(pipe_sync, 0);
    command(one_cycle[0], one_cycle[1]);
    command(perspective[0], 0); // none: the rectangle is flat
    command(combine_modulate[0], combine_modulate[1]);
    command(translucent[0], translucent[1]);
    command(set_prim_color, rgba(color));
    command(set_texture_image, image);
    command(set_tile, load_tile << 24);
    command(load_sync, 0);
    command(load_block, load_tile << 24 | (texels * texels - 1) << 12 | row_step);
    command(pipe_sync, 0);
    command(set_tile | words_a_row << 9, clamp_edge << 18 | mask << 14 | clamp_edge << 8 | mask << 4);
    command(set_tile_size, last << 12 | last);
    command(texture_rectangle | quarters(x + width, screen_width) << 12 | quarters(y + height, screen_height),
            quarters(x, screen_width) << 12 | quarters(y, screen_height));
    command(rectangle_start, 0);
    command(rectangle_steps, step(width) << 16 | step(height));
    command(perspective[0], perspective[1]);
    list_has_modes = false;
    list_has_color = false;
}

float a2ae_lua::draw::text_width(std::string_view text, float pixel) {
    float width = 0;
    for (const char c : text) {
        width += static_cast<float>(c == ' ' ? font_space_width : glyph_of(c).width + 1) * pixel;
    }
    return width;
}

void a2ae_lua::draw::text(std::string_view text, float x, float y, float pixel, Color color) {
    for (const char c : text) {
        if (c == ' ') {
            x += static_cast<float>(font_space_width) * pixel;
            continue;
        }
        const FontGlyph& glyph = glyph_of(c);
        for (int i = 0; i < glyph.runs; i++) {
            const FontRun& run = font_runs[glyph.first_run + i];
            rect(x + static_cast<float>(run.x) * pixel, y + static_cast<float>(run.y) * pixel,
                 static_cast<float>(run.length) * pixel, pixel, color);
        }
        x += static_cast<float>(glyph.width + 1) * pixel;
    }
}

uint32_t a2ae_lua::draw::finish_list() {
    if (memory == nullptr || next == list_begin) {
        return 0;
    }
    command(pipe_sync, 0);
    command(end_list, 0);
    const uint32_t list = list_begin;
    list_begin = next;
    list_has_modes = false;
    list_has_color = false;
    return list;
}
