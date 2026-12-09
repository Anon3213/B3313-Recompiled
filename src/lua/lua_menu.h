// The list of Lua mods as a menu of this program's own, drawn by recompui over the game at the window's resolution
// (lua_overlay.h has what it shows and what the game's picture keeps: the chat, popups and notices).
//
// It looks as Super Mario 64's pause screen and dialog boxes do: the game shaded behind a see-through black panel,
// white text, titles in the game's own HUD font, the HUD's star on each switch, and the game's white triangle beside
// the row chosen. Its tabs are the mods (a list, and beside it the chosen mod's details and its own menu), the
// commands mods gave, and the log. It is worked with the controller, the keyboard or the mouse, with the prompts of
// the device used last.
//
// The mods' Lua runs on the game's thread and the menu on the renderer's. The menu is changed on the game's thread
// by `update`, under the menu's own lock, which recompui also takes while it handles the player's input there. What
// the player does is kept as an `Action` and taken on the game's thread by `take_actions`, which is where the mods'
// functions are called.

#ifndef B3313_LUA_MENU_H
#define B3313_LUA_MENU_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "lua_overlay.h"

namespace a2ae_lua::menu {
    // The menu's looks, which the player picks in the settings (Graphics, "Lua Mods Menu"): the game's pause screen,
    // the program's own menus, and B3313's drained colours.
    enum class Look : uint32_t { Pause, Recompiled, B3313 };
    constexpr size_t skin_count = 3;

    // From any thread: the menu takes the look the next time it opens.
    void set_look(Look look);

    // Everything the menu shows, as the game's thread has it.
    struct Contents {
        std::vector<overlay::ModRow> mods;
        std::vector<overlay::Element> elements;
        std::vector<overlay::Command> commands;
        std::vector<overlay::LogLine> log;
        size_t log_count = 0; // how many lines were ever logged, the last of them `log`'s last
        std::string switched; // what the last switch of a mod did, said under the mod's details
        overlay::HudArt art;  // the game's HUD art, for the titles and the switches
    };

    struct Action {
        enum class What : uint8_t {
            Close,   // the player closed the menu
            Switch,  // switched the mod `id` on or off
            Change,  // pressed `element`'s button or set its value, which `element` holds
            Command, // entered the command `line`, without its slash
            Sound,   // a sound of the menu's for the game to play
        };
        What what;
        std::string id;
        overlay::Element element;
        std::string line;
        overlay::Sound sound = overlay::Sound::Move;
    };

    // Shows the menu with those contents, if no other of the program's menus takes the input: says whether it did.
    bool show(const Contents& contents);
    void hide();
    void update(const Contents& contents);
    std::vector<Action> take_actions();
} // namespace a2ae_lua::menu

#endif
