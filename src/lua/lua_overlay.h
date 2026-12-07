// What sm64coopdx shows a player of a mod outside the game's own picture, drawn here over the game (lua_draw.h):
// the lines mods say in the chat, the mod menu (hook_mod_menu_*), and chat commands (hook_chat_command).
//
// sm64coopdx has a chat box and a pause menu of the PC port's own for these. This program has neither, so one key
// (F2) opens a list over the game: each mod's menu elements, then the commands mods gave, which are chosen from the
// list or typed. The keyboard is read as it stands each frame, as the game has none: letters are taken by a US layout.

#ifndef B3313_LUA_OVERLAY_H
#define B3313_LUA_OVERLAY_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace a2ae_lua::overlay {
    enum class Kind : uint8_t { Text, Button, Checkbox, Slider, Inputbox };

    // One element of a mod's menu, as hook_mod_menu_* gave it and as the player has set it since.
    struct Element {
        Kind kind = Kind::Text;
        std::string mod;  // the mod's name as the list shows it
        int index = 0;    // its place among its mod's elements, which the mod is told and names it by
        std::string name; // for Text, the text itself
        bool checked = false;
        double value = 0;
        double low = 0;
        double high = 0;
        std::string text;
        size_t most = 0;  // an inputbox's most characters
        int callback = 0; // the mod's function, as the caller keeps it
    };

    struct Handlers {
        // The player pressed a button or changed an element's value.
        std::function<void(const Element&)> changed;
        // The player entered a command line, without its slash: the command's name and what follows it.
        std::function<void(const std::string&)> command;
    };

    // Adds an element to its mod's menu and gives its index there.
    int add(Element element);
    // A mod's element by its index, or nullptr.
    Element* find(std::string_view mod, int index);
    // A command for the list: its name without the slash, and what the mod says of it.
    void add_command(std::string name, std::string description);
    // A line for the chat, shown a few seconds. sm64coopdx's colour marks (\#rrggbb\) colour what follows them.
    void message(const std::string& line);

    // How high this program's window is, in its own pixels; 0 before there is one.
    int window_height();

    // Once a frame, where the frame's drawing may be added to: reads the keys and draws. True while the list is
    // open, when the game's controller is to be held still.
    bool frame(const Handlers& handlers);
} // namespace a2ae_lua::overlay

#endif
