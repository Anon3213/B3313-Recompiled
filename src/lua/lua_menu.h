// The program's one menu, over the game and on its start screen, drawn by recompui at the window's resolution (lua_overlay.h has what opens it and what the
// game's picture keeps: the chat, popups and lists).
//
// It is laid out and works as sm64coopdx's menus do (src/pc/djui there; its team gave leave to follow its style and
// behaviour, and all of it is written anew here), under this program's own name and, unless the player picks one of
// sm64coopdx's themes, in its own colours (lua_theme.h): a panel at the screen's left, whose buttons open further
// panels that slide down over it, Back and B going up again. The first has the mods, the commands they gave, the
// options, the mods' own menus, and quitting; the options have the program's settings, its controls and its texture
// packs; the log is sm64coopdx's console. Before a game starts the first panel is the start screen's instead.
// RecompFrontend's own settings window and prompts are never shown: what would open them is given to this menu
// (`take_over`), a prompt as a panel that asks. A list longer than a page is turned with L and R. Its letters are the game's, where the player's ROM was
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
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lua_net.h"
#include "lua_overlay.h"

namespace a2ae_lua::menu {
    // The session of B3313 Extended Multiplayer this game is in, as the bridge tells it.
    struct Session {
        net::MenuLists lists;
        net::MenuState state;
        net::Players players;
        // How the host has the game play (MpPeople.settings): flags 1 no bumping, 2 stay after a star, 4 pause
        // anywhere, 16 no nametags; then the knockback, 0 normal, 1 weak, 2 strong.
        std::array<uint8_t, 2> settings{};
    };

    // Everything the menu shows, as the game's thread has it.
    struct Contents {
        std::vector<overlay::ModRow> mods;
        std::vector<overlay::Element> elements;
        std::vector<overlay::Command> commands;
        std::vector<overlay::LogLine> log;
        size_t log_count = 0; // how many lines were ever logged, the last of them `log`'s last
        std::string switched; // what the last switch of a mod did, said with what is said of a mod
        // The game's HUD art, for the titles: shared, as the contents are taken anew at each change and it is large.
        std::shared_ptr<const overlay::HudArt> art = std::make_shared<const overlay::HudArt>();
        std::optional<Session> session = std::nullopt; // nothing for a game that plays alone
        bool before_game = false; // it is the start screen's
        std::string play;         // there, the game its Play button starts; nothing while no ROM is stored
    };

    struct Action {
        enum class What : uint8_t {
            Close,   // the player closed the menu
            Switch,  // switched the mod `id` on or off
            Change,  // pressed `element`'s button or set its value, which `element` holds
            Command, // entered the command `line`, without its slash
            Sound,   // a sound of the menu's for the game to play
            Say,     // a `line` for the session's chat, a command with its slash
            Set,     // the player's `setting` in the session (b3313_link.h's set_minimap and the rest) to `value`
            Play,    // on the start screen: start the game
            LoadRom, // on the start screen: pick a ROM
        };
        What what;
        std::string id;
        overlay::Element element;
        std::string line;
        overlay::Sound sound = overlay::Sound::Choose;
        bool closes = false; // of a Say: the menu closes, so that the answer in the chat is seen
        uint8_t setting = 0;
        uint8_t value = 0;
    };

    // Shows the menu with those contents, if no other of the program's menus takes the input: says whether it did.
    bool show(const Contents& contents);
    // The Console over the menu just shown, as sm64coopdx's console key opens its own.
    void show_console();
    void hide();
    bool shown();
    void update(const Contents& contents);
    std::vector<Action> take_actions();

    // Puts this menu in the place of RecompFrontend's settings window and prompts, before the window opens.
    void take_over();
    // What asks for the menu while it is not shown: Escape or the controller's menu button within the last second,
    // forgotten once told, or a prompt, which waits until it is shown.
    enum class Asked : uint8_t { Nothing, Menu, Prompt };
    Asked take_asked();
    // Tells the player something in a panel of its own, from any thread.
    void tell(std::string title, std::string words);

    // The program's version, told before the game starts.
    void set_version(std::string_view version);
} // namespace a2ae_lua::menu

#endif
