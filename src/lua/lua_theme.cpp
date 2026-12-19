// The menu's themes (lua_theme.h).

#include "lua_theme.h"

#include <atomic>

namespace {
    using a2ae_lua::theme::Color;
    using a2ae_lua::theme::Theme;

    constexpr Color gray(uint8_t shade, uint8_t alpha = 255) {
        return { shade, shade, shade, alpha };
    }

    // sm64coopdx's title letters, and the blue its controls are bordered in under the cursor and while pressed.
    constexpr std::array<Color, 4> coopdx_title{ { { 0xFF, 0x30, 0x30, 255 }, { 0x40, 0xE7, 0x40, 255 }, { 0x40, 0xB0, 0xFF, 255 }, { 0xFF, 0xEF, 0x40, 255 } } };
    constexpr Color hover_blue{ 0, 120, 215, 255 };
    constexpr Color down_blue{ 0, 84, 153, 255 };
    constexpr Color hover_ice{ 229, 241, 251, 255 };
    constexpr Color down_ice{ 204, 228, 247, 255 };

    std::atomic<size_t> chosen{ a2ae_lua::theme::first_theme };
    std::atomic<bool> in_the_middle{ false };
    std::atomic<bool> no_popups{ false };
    std::atomic<bool> fps_shown = false;
    std::atomic<bool> ping_shown = false;
    std::atomic<bool> shaded = true;
} // namespace

// B3313 Recompiled's is the colours of its icon: night blue for the panels, the star's gold for what is pointed at, and
// gold, sky, grass and white for the titles. The others are sm64coopdx's (src/pc/djui/djui_panel_menu.c's and
// djui_theme.c's values).
const std::array<Theme, a2ae_lua::theme::count> a2ae_lua::theme::themes{ {
    { "B3313", "B3313",
      { { 13, 27, 58, 255 }, { 58, 88, 150, 255 }, gray(230) },
      { { 24, 58, 128, 255 }, { 255, 216, 59, 255 }, gray(255) },
      { { 36, 82, 170, 255 }, { 210, 122, 0, 255 }, gray(255) },
      { 5, 12, 30, 230 }, { 12, 42, 102, 210 }, { 120, 150, 205, 255 }, gray(230), { 255, 216, 59, 255 },
      { { { 255, 216, 59, 255 }, { 92, 176, 255, 255 }, { 88, 208, 98, 255 }, { 255, 255, 255, 255 } } }, false },
    { "Dark", "Dark",
      { gray(22), gray(75), gray(220) }, { gray(80), hover_blue, gray(220) }, { gray(100), down_blue, gray(220) },
      { 0, 0, 0, 230 }, { 0, 0, 0, 200 }, gray(173), gray(220), hover_blue, coopdx_title, false },
    { "Light", "Light",
      { gray(222), gray(75), gray(11) }, { hover_ice, hover_blue, gray(11) }, { down_ice, down_blue, gray(11) },
      { 0, 0, 0, 230 }, { 0, 0, 0, 200 }, gray(173), gray(220), hover_blue, coopdx_title, false },
    { "FileSelect", "File Select",
      { { 200, 215, 197, 255 }, { 74, 79, 74, 255 }, gray(11) }, { hover_ice, hover_blue, gray(11) }, { down_ice, down_blue, gray(11) },
      { 208, 165, 32, 255 }, { 182, 135, 8, 255 }, gray(173), gray(220), hover_blue, coopdx_title, true },
    { "Mario", "Mario",
      { { 255, 227, 0, 255 }, { 196, 165, 0, 255 }, gray(11) }, { hover_ice, hover_blue, gray(11) }, { down_ice, down_blue, gray(11) },
      { 76, 116, 201, 235 }, { 255, 82, 82, 200 }, gray(173), gray(220), hover_blue, coopdx_title, true },
    { "Odyssey", "Odyssey",
      { gray(255), gray(200), gray(11) }, { hover_ice, hover_blue, gray(11) }, { down_ice, down_blue, gray(11) },
      { 247, 0, 37, 200 }, { 255, 255, 255, 200 }, gray(173), gray(220), hover_blue, coopdx_title, true },
} };

void a2ae_lua::theme::set(size_t theme) {
    chosen.store(theme < count ? theme : 0);
}

const Theme& a2ae_lua::theme::current() {
    return themes[chosen.load()];
}

void a2ae_lua::theme::set_centered(bool centered) {
    in_the_middle.store(centered);
}

bool a2ae_lua::theme::centered() {
    return in_the_middle.load();
}

void a2ae_lua::theme::set_popups_off(bool off) {
    no_popups.store(off);
}

bool a2ae_lua::theme::popups_off() {
    return no_popups.load();
}

void a2ae_lua::theme::set_shows_fps(bool shown) {
    fps_shown.store(shown);
}

bool a2ae_lua::theme::shows_fps() {
    return fps_shown.load();
}

void a2ae_lua::theme::set_shows_ping(bool shown) {
    ping_shown.store(shown);
}

bool a2ae_lua::theme::shows_ping() {
    return ping_shown.load();
}

void a2ae_lua::theme::set_gradients(bool on) {
    shaded.store(on);
}

bool a2ae_lua::theme::gradients() {
    return shaded.load();
}
