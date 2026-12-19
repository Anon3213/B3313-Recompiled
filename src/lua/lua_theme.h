// The colours of the menu and the list of players: B3313 Recompiled's own, and those of sm64coopdx's five themes, whose
// shapes and behaviour the menu follows (lua_menu.h). The player picks one in the settings or in the menu itself.
//
// The menu is drawn by recompui and the list of players by the game's own display lists, so the colours are kept apart
// from both.

#ifndef B3313_LUA_THEME_H
#define B3313_LUA_THEME_H

#include <array>
#include <cstddef>
#include <cstdint>

#include "lua_draw.h"

namespace a2ae_lua::theme {
    using draw::Color;

    // A control as it stands: its ground, the border around it, and its words.
    struct Control {
        Color fill, edge, text;
    };

    struct Theme {
        const char* key;  // what the settings file calls it
        const char* name; // what the player does
        Control idle, hover, down;
        Color panel, panel_edge;
        Color row_edge;                  // a checkbox's or a slider's border, and what fills it
        Color row_fill;
        Color row_hover;
        std::array<Color, 4> title;      // a title's letters, by turns
        bool hud_titles_as_drawn;        // titles in the colours of the game's own HUD letters instead
    };

    constexpr size_t count = 6;
    extern const std::array<Theme, count> themes;

    // What the player chose, from any thread. `set` takes a number past the last as the first.
    void set(size_t theme);
    const Theme& current();

    // Whether the menu's panels stand in the screen's middle, not at its left, and whether popups are left out.
    void set_centered(bool centered);
    bool centered();
    void set_popups_off(bool off);
    bool popups_off();
    // Whether the game's frames a second are shown at the screen's lower left, as sm64coopdx's Show FPS.
    void set_shows_fps(bool shown);
    bool shows_fps();
    // Whether the player's round trip to the server is shown there too, in a session, as sm64coopdx's Show Ping.
    void set_shows_ping(bool shown);
    bool shows_ping();
    // Whether the menu's panels shade from their colour at the top to a darker one at the bottom, as sm64coopdx's
    // Gradients.
    void set_gradients(bool on);
    bool gradients();

    // The settings these are kept as, in the program's General tab.
    constexpr const char* theme_option = "menu_theme";
    constexpr uint32_t first_theme = 1; // Dark, as sm64coopdx starts
    constexpr const char* centered_option = "menu_centered";
    constexpr const char* popups_off_option = "disable_popups";
    constexpr const char* show_fps_option = "show_fps";
    constexpr const char* show_ping_option = "show_ping";
    constexpr const char* gradients_option = "menu_gradients";
    constexpr const char* scale_option = "menu_scale";
} // namespace a2ae_lua::theme

#endif
