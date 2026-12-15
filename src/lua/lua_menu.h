// The menu over the game, drawn by recompui at the window's resolution (lua_overlay.h has what opens it and what the
// game's picture keeps: the chat, popups and lists).
//
// It is laid out and works as sm64coopdx's menus do (src/pc/djui there; its team gave leave to follow its style and
// behaviour, and all of it is written anew here), under this program's own name and, unless the player picks one of
// sm64coopdx's themes, in its own colours (lua_theme.h): a panel at the screen's left, whose buttons open further
// panels that slide down over it, Back and B going up again. The first has the mods, the commands they gave, the
// options, the mods' own menus, and quitting; the options have the program's settings; the log is sm64coopdx's
// console. A list longer than a page is turned with L and R. Its letters are the game's, where the player's ROM was
// read (menu_font.h), and so is the hand that points.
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
#include <string_view>
#include <vector>

#include "lua_overlay.h"

namespace a2ae_lua::menu {
    // Everything the menu shows, as the game's thread has it.
    struct Contents {
        std::vector<overlay::ModRow> mods;
        std::vector<overlay::Element> elements;
        std::vector<overlay::Command> commands;
        std::vector<overlay::LogLine> log;
        size_t log_count = 0; // how many lines were ever logged, the last of them `log`'s last
        std::string switched; // what the last switch of a mod did, said with what is said of a mod
        overlay::HudArt art;  // the game's HUD art, for the titles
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
        overlay::Sound sound = overlay::Sound::Choose;
    };

    // Shows the menu with those contents, if no other of the program's menus takes the input: says whether it did.
    bool show(const Contents& contents);
    void hide();
    void update(const Contents& contents);
    std::vector<Action> take_actions();

    // The program's version, told before the game starts.
    void set_version(std::string_view version);
} // namespace a2ae_lua::menu

#endif
