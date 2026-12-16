// The mods' sync tables, kept for each mod and shared through B3313 Extended Multiplayer's session when its bridge
// started this game with a link to it (B3313_MOD_LINK and B3313_MOD_LINK_SECRET in the environment). The session's
// server keeps each shared mod's tables and puts every change in one order, which every game applies, so all hold the
// same tables; a game's own writes show at once and give way to the server's values once the server has them. The
// messages and the link are those of that project's protocol/src/mods.rs and bridge/src/mod_link.rs, byte for byte:
// every number of them is that project's, from b3313_link.h, which its bridge writes from its Rust code.
//
// A mod's tables are reached by `which` (the global table, or a player's by sm64coopdx's local index, 0 being this
// game's player) and a path of keys. Alone (no session, or the mod not shared in it) they are this game's own, as in
// sm64coopdx's single player. Joining a session, the game gives the server its own player's table, and the global one
// if the server asks it, and goes on showing its own tables, writes staying here, until it has all the server has:
// then the server's tables take their place, and `Listener::valid` says so.

#ifndef B3313_LUA_NET_H
#define B3313_LUA_NET_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "b3313_link.h"

namespace a2ae_lua::net {
    using namespace b3313_link;

    enum class ValueKind : uint8_t { Nil, False, True, Integer, Float, Text, Table };

    // A field's value as Lua holds it: a number keeps whether it is an integer.
    struct Value {
        ValueKind kind = ValueKind::Nil;
        int64_t integer = 0;
        double number = 0;
        std::string text;
    };
    bool operator==(const Value& a, const Value& b);

    // A key of a sync table: text, or an integer.
    struct Key {
        bool is_text = false;
        int64_t integer = 0;
        std::string text;
    };
    bool operator<(const Key& a, const Key& b);
    bool operator==(const Key& a, const Key& b);
    using Path = std::vector<Key>;
    // A message's table, as network_send takes it: strings, numbers and booleans, by keys that are text or integers.
    using Entries = std::vector<std::pair<Key, Value>>;

    // `which` of the global table; a player's table is their local index, 0 to 15.
    constexpr int global_table = -1;

    // What a game tells the others of its Mario beyond what the session shows of every player (`mario_bytes`): read
    // and written only by the games, the server passing it on as it came.
    using Mario = std::array<uint8_t, mario_bytes>;

    // A colour of the bridge's: a player's cap.
    using Rgb = std::array<uint8_t, 3>;

    // A line of the session's chat, whole: who said it, their name and colour if a player, and what they said. A
    // status line says how things stand, as the time left to join again, and takes the place of one just before it.
    enum class Speaker : uint8_t { Player, Server, Bridge, Status, Me };
    struct ChatLine {
        Speaker speaker = Speaker::Server;
        Rgb color{};
        std::string name;
        std::string text;
    };

    // What the chat shows besides its lines: the line being typed, if it is open; whether the mouse rests on it, which
    // shows it as an open chat does; large text; the most lines shown while it is closed and the seconds each shows;
    // how many pages the player went back through it; and where in the line, as bytes, the cursor is and the other end
    // of what is selected, the same place with nothing selected.
    struct ChatView {
        std::optional<std::string> draft;
        size_t cursor = 0;
        size_t anchor = 0;
        bool hovering = false;
        bool large = false;
        uint8_t lines_most = 0;
        uint8_t seconds = 0;
        uint16_t pages_back = 0;
    };

    // A popup: a player, by name and colour, and what became of them, which may hold a line end.
    struct Notice {
        Rgb color{};
        std::string name;
        std::string words;
    };

    // A player of the session as its list and the names over the others' Marios show them: the remote slot their state
    // is in (`own_row` for this game's own player, first in the list), their role (0 a player, 1 a moderator, 2 the
    // host), the colour of their cap, their name, and what follows it (their stars, and this game's own the timer).
    struct Player {
        uint8_t slot = own_row;
        uint8_t role = 0;
        Rgb color{};
        std::string name;
        std::string after;
    };
    // Everyone in the session.
    struct Players {
        std::vector<Player> rows;
    };

    // What the menu is made of for a session, told once: the colours a player may wear, what the session may forbid, and
    // the levels a warp may go to.
    struct Outfit {
        std::string name;
        Rgb cap{};
        Rgb overalls{};
    };
    struct RuleInfo {
        std::string word; // which the chat's commands name it by
        std::string covers;
    };
    struct MenuLists {
        std::vector<Outfit> outfits;
        std::vector<RuleInfo> rules;
        std::vector<uint8_t> levels;
    };

    // How the session stands, as the menu shows it: this game's player and what they wear (their place in `outfits`, or
    // `outfit_unknown`), a bit for each rule turned off in the order of `rules`, the game played (`game_none` and the
    // rest), the player's own settings (`flag_minimap` and the rest, and the keys as characters, 0 for none), and
    // each other player's number by the remote slot the list has them in.
    struct MenuState {
        uint8_t me = 0;
        uint8_t outfit = outfit_unknown;
        uint8_t rules_off = 0;
        uint8_t game = game_none;
        uint8_t flags = 0;
        uint8_t chat_lines = 0;
        uint8_t chat_seconds = 0;
        uint8_t chat_key = 0;
        uint8_t map_key = 0;
        std::vector<std::pair<uint8_t, uint8_t>> numbers;
    };

    // What the Lua layer is told, on the game's thread, during `turn`.
    class Listener {
    public:
        virtual ~Listener() = default;
        // A field shown to `mod` changed by what the session sent, not by the mod's own write.
        virtual void changed(size_t mod, int which, const Path& path, const Value& old, const Value& now) = 0;
        // Another player's game now shares the mod, or no longer does, by their local index.
        virtual void joined(size_t mod, int index) = 0;
        virtual void left(size_t mod, int index) = 0;
        // The mod's tables are the session's from now on.
        virtual void valid(size_t mod) = 0;
        // Another game running the mod sent it a message (send).
        virtual void received(size_t mod, const Entries& entries) = 0;
        // The newest of what the game of the player at local index `index` said of its Mario (send_mario).
        virtual void mario(int index, const Mario& mario) = 0;
        virtual void say(const std::string& line) = 0;
        // The session's chat, which this game draws itself (lua_overlay.h), as the bridge gives it: a line whole; what
        // is shown besides the lines, the line being typed among it; and a popup of a player's news.
        virtual void chat_line(const ChatLine& line) = 0;
        virtual void chat_view(const ChatView& view) = 0;
        virtual void notice(const Notice& notice) = 0;
        // The player typed one of the mods' commands in the chat (add_chat_command): the line without its slash.
        virtual void chat_command(const std::string& line) = 0;
        // Who is in the session, whenever that changes: this game draws the list and the names over the others too.
        virtual void players(const Players& players) = 0;
        // What the menu has of the session.
        virtual void menu_lists(const MenuLists& lists) = 0;
        virtual void menu_state(const MenuState& state) = 0;
        // The link closed: the bridge draws the chat, the list and the names in the game's picture again, from now on.
        virtual void chat_ended() = 0;
    };

    // A mod the game runs, by the number the Lua layer knows it by, before `start`: its name and the SHA-256 of its
    // files. A mod with no name (an empty one) is never shared.
    void add_mod(size_t mod, const std::string& name, const std::array<uint8_t, 32>& hash);

    // A chat command a mod gave and what the mod says of it, at any time: the bridge sends those typed in the chat to
    // `Listener::chat_command`, completes their names with Tab and lists them in /help. One whose name cannot be typed
    // there, or that the list has no room for (b3313_link.h's limits), is left out, and a long description is cut.
    void add_chat_command(std::string_view name, std::string_view description);

    // What the player does in the menu, for the bridge: a line as if typed in the session's chat, a command with its
    // slash; one of the player's settings (`set_minimap` and the rest) and its value; and whether the menu is open,
    // while which the keys are not the chat's. Nothing with no session.
    void say_in_session(std::string_view line);
    void set_in_session(uint8_t setting, uint8_t value);
    void tell_menu_open(bool open);

    // Opens the link if the environment names one.
    void start(Listener& listener);

    // Once a frame: what the session sent is applied and what the mods wrote is sent.
    void turn();

    // The field at `path` of a table as the mod is shown it, or nullptr for none.
    const Value* get(size_t mod, int which, const Path& path);

    // The keys of the table at `path`, in their order.
    std::vector<Key> keys(size_t mod, int which, const Path& path);

    // Full: refused as the mod's tables have no room for it, which is the mod's as a whole and not the field's.
    enum class Wrote : uint8_t { Changed, Same, Refused, Full };
    // The mod writes a field. `old` is what it held; `why` says why a write was refused, empty when it is not worth a
    // line (another player's table that is not in the mod).
    Wrote set(size_t mod, int which, const Path& path, const Value& value, Value& old, std::string& why);

    // The mod sends `entries` to every other game in its session that runs it, or to the player at local index `to`.
    // A reliable message arrives once, in its order, and the game it reaches has by then all the mod wrote before
    // sending it; one not reliable may be lost. False if it went nowhere: with `why` if it was refused, with `why`
    // empty if there is nobody to have it (alone, joining, or `to` not in the mod).
    bool send(size_t mod, std::optional<int> to, bool reliable, const Entries& entries, std::string& why);

    // Sends the others in the session this game's Mario, if it is in any shared mod; the bridge sends the newest ten
    // times a second, and the server only to the games in a shared mod that see this player in full.
    void send_mario(const Mario& mario);

    // The number the session knows a mod by, once its tables are the session's; and the mod the session knows by
    // `number`, if its tables are this game's too. The same number names the same mod in every game.
    std::optional<uint8_t> session_number(size_t mod);
    std::optional<size_t> mod_numbered(uint8_t number);

    // Whether the mod's game is sm64coopdx's server for it: alone always, and in a session the game the server names.
    bool is_authority(size_t mod);

    // Whether the mod sees the player at local index `index` (0 is this game's own): once its tables are the session's,
    // only if their game runs it, as decided for the design. None until then, when the session as the game shows it
    // stands: alone, joining, with no link, or where the server shares no mod.
    std::optional<bool> sees(size_t mod, int index);

    // A key that names a field of a mod's tables apart from every other, for hooks on a field.
    std::string hook_key(int which, const Path& path);

    // SHA-256, fed in pieces.
    class Sha256 {
    public:
        Sha256();
        void add(std::string_view bytes);
        std::array<uint8_t, 32> finish();

    private:
        void block(const uint8_t* data);
        std::array<uint32_t, 8> state_;
        std::array<uint8_t, 64> buffer_{};
        size_t buffered_ = 0;
        uint64_t length_ = 0;
    };
} // namespace a2ae_lua::net

#endif
