// What sm64coopdx shows a player of its mods outside the game's own picture: the mod menu, chat commands, the lines
// mods say in the chat, popups, and the notice that a mod's script failed.
//
// sm64coopdx has a pause panel, a chat box and a console of the PC port's own for these. This program has one menu
// instead (lua_menu.h), opened much as sm64coopdx's panel is, with L while the game is paused (sm64coopdx has R,
// which B3313's own pause screen uses), or with Escape, the controller's menu button or F2 at any time: the mods there are with a switch for each and each
// one's own menu, the commands mods gave, and a log of what mods printed and where they failed. The chat lines,
// popups and notices belong to the game's picture and are drawn into it here (lua_draw.h).

#ifndef B3313_LUA_OVERLAY_H
#define B3313_LUA_OVERLAY_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "lua_net.h"

namespace a2ae_lua::overlay {
    enum class Kind : uint8_t { Text, Button, Checkbox, Slider, Inputbox };

    // One element of a mod's menu, as hook_mod_menu_* gave it and as the player has set it since.
    struct Element {
        Kind kind = Kind::Text;
        std::string mod;  // the mod's name as the list shows it
        int index = 0;    // its number among all mods' elements, which a mod is told and names it by
        std::string name; // for Text, the text itself
        bool checked = false;
        double value = 0;
        double low = 0;
        double high = 0;
        std::string text;
        size_t most = 0;  // an inputbox's most characters
        int callback = 0; // the mod's function, as the caller keeps it
    };

    // What a mod cost over the last second (thirty of the game's frames), shown beside its name.
    struct ModCost {
        double average_ms = 0; // the time a frame spent in its functions, on average
        double worst_ms = 0;   // and in the frame that took the longest
        size_t bytes = 0;      // Lua's memory that its functions made and that is still held
    };

    // A mod as the list of mods shows it, with its switch.
    struct ModRow {
        std::string id;
        std::string name;
        std::string description;
        std::string category;
        std::string status; // a word after its name for what became of it ("not run", "stopped"), or nothing
        std::string note;   // why, shown under the list while the row is chosen
        bool enabled = true;
        // What it uses that is not here (functions not written, events never called, DynOS files), which marks it
        // "partial".
        std::vector<std::string> missing;
        bool measured = false; // whether `cost` is known: only for a mod that runs, from its first second
        ModCost cost;
    };

    // What switching a mod did besides: the mods switched off with it, by id, and what to tell the player.
    struct Switched {
        std::vector<std::string> also_off;
        std::string said;
        bool refused = false; // the mod is not the player's to switch: it stays as it was
    };

    // A chat command a mod gave: its name without the slash, and what the mod says of it.
    struct Command {
        std::string name;
        std::string description;
    };

    // A line of the log; a fault is one a mod's script failed with.
    struct LogLine {
        std::string text;
        bool is_fault;
    };

    // The game's first controller as the game read it this frame: its buttons held and its stick, and whether the game
    // is paused.
    struct Pad {
        uint16_t down = 0;
        int stick_x = 0;
        int stick_y = 0;
        bool paused = false;
    };

    // Sounds of Super Mario 64's own, where sm64coopdx plays them: a panel of the menu opened or left or a button
    // pressed, another's line of the chat, one's own, and a popup.
    enum class Sound : uint8_t { Choose, MessageIn, MessageOut, Popup };

    // Pictures of the game's own HUD, as its memory holds them when the menu opens: 16 by 16 texels of RGBA 5551 each,
    // its font's letters and digits by character (those the game has) and its star, empty if the game has none loaded.
    struct HudArt {
        std::map<char, std::vector<uint16_t>> letters;
        std::vector<uint16_t> star;
    };

    // Another player as the game has them this frame, by the remote slot their state is in.
    struct Seen {
        bool in_game = false; // the game has their state: they are in a level, which `level` and `area` say
        int level = 0;
        int area = 0;
        bool on_screen = false; // their Mario is drawn this frame and the place over his head is ahead of the camera
        float x = 0;            // that place on the screen, in the game's pixels
        float y = 0;
        float depth = 0;        // and how far ahead of the camera, in the level's units
    };

    // What of the game the list of players and the names over the others are drawn from, read once a frame.
    using b3313_link::remote_slots;
    struct Scene {
        int level = 0; // this game's own
        int area = 0;
        float fov_scale = 1; // how much larger things look than at the game's usual field of view, 45 degrees
        uint32_t mario_head = 0; // the address of the game's HUD picture of Mario's head, 0 if it has none loaded
        bool name_tags = true;   // the session's settings leave the names over the players on
        std::array<Seen, remote_slots> others;
    };

    struct Handlers {
        // The player pressed a button or changed an element's value.
        std::function<void(const Element&)> changed;
        // The player entered a command line, without its slash: the command's name and what follows it.
        std::function<void(const std::string&)> command;
        // The player switched a mod on or off.
        std::function<Switched(const ModRow&)> switched;
        std::function<void(Sound)> sound;
        // The game's HUD art, read on the game's thread as the menu opens.
        std::function<HudArt()> art;
        // The address the game's display lists name its HUD picture of a character by (a letter, a digit, * for the
        // star), 0 for one it has none of.
        std::function<uint32_t(char)> hud_picture;
        // The game as the list of players and the names over the others are drawn from it.
        std::function<Scene()> scene;
    };

    // Adds an element to its mod's menu and gives its number.
    int add(Element element);
    // The element of that number, or nothing. Finding changes nothing: what changes one calls `touched`.
    Element* find(int index);
    // An element was changed: the open menu is told at its next frame.
    void touched();
    // A command for the list: its name without the slash, and what the mod says of it.
    void add_command(std::string name, std::string description);
    void set_mods(std::vector<ModRow> mods);
    // Says what became of a mod since the game started: its status word and why.
    void set_mod_status(const std::string& id, std::string status, std::string note);
    void set_mod_cost(const std::string& id, const ModCost& cost);
    void set_mod_missing(const std::string& id, std::vector<std::string> missing);

    // A line for the chat, shown ten seconds as sm64coopdx shows one. Its colour marks colour what follows them.
    void message(const std::string& line);
    // A popup, at the upper right for six seconds, as high as `lines` lines need.
    void popup(const std::string& text, int lines);
    // The session's chat as the bridge gives it (lua_net.h): its lines among the mods' own, what is shown of it besides
    // them, and its popups.
    void chat_line(const net::ChatLine& line);
    void chat_view(const net::ChatView& view);
    void notice(const net::Notice& notice);
    // Who is in the session, which the list of players and the names over the others' Marios show as sm64coopdx shows
    // its own: the list while D-pad down (the button the game's own list is held up with) or Tab (sm64coopdx's key)
    // is held, the names always.
    void players(const net::Players& players);
    // What the menu has of the session.
    void session_lists(const net::MenuLists& lists);
    void session_state(const net::MenuState& state);
    // How the session's host has the game play, as the bridge writes it into the mailbox (MpPeople.settings): the
    // flags, then the knockback. Given every frame; the menu is told only of a change.
    void game_settings(std::array<uint8_t, 2> settings);
    // The player's round trip to the server in milliseconds, as the bridge writes it into the mailbox for the list of
    // players; empty with no bridge. Given every frame.
    void ping(std::string milliseconds);

    // Whether this game draws the session's players now, when the game's own list is kept from its button.
    bool draws_players();
    // Once a frame, with the buttons the game read held: whether the list is held up.
    void list_input(uint16_t buttons_down);
    // The session's chat and players are no longer this game's to draw: the session's lines and popups go, and the
    // mods' stay.
    void chat_ended();
    // A line for the log; a fault is one a mod's script failed with.
    void log(const std::string& line, bool is_fault);
    // The notice sm64coopdx gives of a mod whose script failed, for five seconds from its latest failure.
    void fault(const std::string& mod);
    // The notice of a mod stopped for safety, in the same place for as long: its functions are not run any more, which
    // sm64coopdx's notice would not say.
    void stopped(const std::string& mod);

    // How high this program's window is, in its own pixels; 0 before there is one.
    int window_height();

    // Once a frame, when the game has read its controllers: opens and closes the menu, and does what the player did in
    // it. True while it is open, or a key or button that closed it is still held, when the game's controllers are to
    // read as untouched.
    bool input(const Pad& pad, const Handlers& handlers);
    // Once a frame, where the frame's drawing may be added to: the chat, popups and notices.
    void draw(const Handlers& handlers);
} // namespace a2ae_lua::overlay

#endif
