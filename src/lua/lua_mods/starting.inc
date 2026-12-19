// Starting the mods, a session's sync tables and the others' Marios.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- Starting ---

    // What a mod's files hold that is not read here: DynOS's folders, sounds (nothing here plays them) and compiled
    // Lua.
    std::vector<std::string> files_not_read(const modlist::Mod& mod) {
        static const std::pair<const char*, const char*> folders[] = {
            { "actors/", "DynOS models (actors)" }, { "data/", "DynOS behaviors (data)" }, { "textures/", "DynOS textures" },
            { "levels/", "DynOS levels" },          { "sound/", "sound files" },
        };
        std::vector<std::string> found;
        for (const auto& [folder, what] : folders) {
            if (std::any_of(mod.all_files.begin(), mod.all_files.end(), [&](const std::string& file) { return file.starts_with(folder); })) {
                found.emplace_back(what);
            }
        }
        if (std::any_of(mod.all_files.begin(), mod.all_files.end(), [](const std::string& file) { return file.ends_with(".luac"); })) {
            found.emplace_back("compiled Lua (.luac)");
        }
        return found;
    }

    // Which of the mods that are on run: all but one that shares an `incompatible` tag with a mod before it in the
    // load order, or a mod of the player's that shares one with a mod of the session's server, which runs for the
    // session as the player chose as they joined; and none when the game stopped with mods the time before. The rows of
    // the list's mods page say what became of each: a switch shows whether the mod runs at the next start, so one not
    // run for a tag shows as off, and switching it on switches off the one it gave way to (switch_mod).
    std::vector<overlay::ModRow> choose_mods(const std::vector<modlist::Mod>& mods, const Stopped& stopped) {
        std::vector<overlay::ModRow> rows;
        for (const modlist::Mod& mod : mods) {
            overlay::ModRow row{ mod.id, mod.name, mod.description, mod.category, {}, {}, mod.enabled, files_not_read(mod) };
            if (modlist::from_server(mod)) {
                row.status = "server's";
                row.note = "The session's server offered this mod, and it runs for this session in place of any of yours "
                           "of its name. Which of the server's mods are taken is chosen as the game is joined.";
            }
            if (mod.enabled && stopped.before) {
                row.status = "not run";
                row.note = mod.id == stopped.mod_id
                               ? "Not run this time: the game stopped last time while this mod ran " + stopped.what +
                                     ". It runs again at the next start; switch it off if the game stops again."
                               : "Not run this time, as the game stopped last time" + when_it_stopped(stopped) +
                                     ". It runs again at the next start.";
            } else if (mod.enabled) {
                std::string tag;
                const modlist::Mod* clash = nullptr;
                const bool server = modlist::from_server(mod);
                // A server's mod gives way only to another server's mod before it; a mod of the player's, to any
                // mod before it and to every server's mod.
                for (auto other = loaded.begin() + 1; clash == nullptr && other != loaded.end(); ++other) {
                    if ((!server || modlist::from_server(other->info)) && !(tag = modlist::shared_tag(mod, other->info)).empty()) {
                        clash = &other->info;
                    }
                }
                for (auto other = mods.begin(); clash == nullptr && !server && other != mods.end(); ++other) {
                    if (modlist::from_server(*other) && !(tag = modlist::shared_tag(mod, *other)).empty()) {
                        clash = &*other;
                    }
                }
                if (clash != nullptr && modlist::from_server(*clash) && !server) {
                    row.enabled = false;
                    row.status = "not run";
                    row.note = "Not run this session: it and the server's " + clash->name + " are both '" + tag + "', and " +
                               clash->name + " runs for the session.";
                    say(mod.name + " is not run: it and the server's " + clash->name + " are both '" + tag + "'");
                } else if (clash != nullptr) {
                    row.enabled = false;
                    row.status = "not run";
                    row.note = "Not run: it and " + clash->name + " are both '" + tag + "', and " + clash->name +
                               " runs. Switching this one on switches " + clash->name + " off.";
                    say(mod.name + " is not run: it and " + clash->name + " are both '" + tag + "'");
                } else {
                    loaded_by_id[mod.id] = loaded.size();
                    loaded.push_back({ mod });
                    missing.push_back(row.missing);
                    for (const std::string& what : row.missing) {
                        say(mod.name + " has " + what + ", which this program does not read");
                    }
                }
            }
            rows.push_back(std::move(row));
        }
        for (auto* by_mod : { &spent_this_frame, &spent_this_second, &slowest_this_second }) {
            by_mod->resize(loaded.size());
        }
        memory_held.resize(loaded.size());
        return rows;
    }

    // The list's switch: a mod switched on switches off the mods it shares a tag with, as two such do not both run.
    overlay::Switched switch_mod(const overlay::ModRow& row) {
        constexpr const char* later = "Applies the next time the game starts.";
        overlay::Switched done;
        const std::vector<modlist::Mod> mods = modlist::find();
        const auto mod = std::find_if(mods.begin(), mods.end(), [&](const modlist::Mod& one) { return one.id == row.id; });
        // A server's mod, run or not, is not the player's to switch: its id in disabled.txt would switch off the
        // player's own mod of that name once the server's is gone.
        if (mod != mods.end() && modlist::from_server(*mod)) {
            done.refused = true;
            done.said = "This mod is the server's: whether it runs is chosen as the game joins a session.";
            return done;
        }
        modlist::set_enabled(row.id, row.enabled);
        if (!row.enabled || mod == mods.end()) {
            return done;
        }
        std::string names;
        for (const modlist::Mod& other : mods) {
            // A server's mod is not switched off from here; the player's mod gives way to it while it runs.
            if (modlist::from_server(other)) {
                continue;
            }
            if (other.id != mod->id && other.enabled && !modlist::shared_tag(*mod, other).empty()) {
                modlist::set_enabled(other.id, false);
                done.also_off.push_back(other.id);
                names += (names.empty() ? "" : ", ") + other.name;
            }
        }
        if (!names.empty()) {
            done.said = "Switched off " + names + ", which " + row.name + " does not run with. " + later;
        }
        return done;
    }

    // The program's version, which main.cpp tells (a2ae_lua::set_program_version), and the B3313 being played.
    std::string program_version;

    std::string game_word() {
        // The runtime's game id is "b3313.<word>.mp" (src/main/games.cpp).
        const std::u8string id = recomp::current_game_id();
        const size_t first = id.find(u8'.');
        const size_t second = first == std::u8string::npos ? first : id.find(u8'.', first + 1);
        return second == std::u8string::npos ? std::string{} : utf8(id.substr(first + 1, second - first - 1));
    }

    // The versions a mod can check: sm64coopdx's, of the version this layer follows (its source at 8cd6e59, v1.5.1),
    // and this program's own, for mods written for B3313: its version and which B3313 runs, as their levels differ.
    void set_versions(lua_State* L) {
        lua_pushliteral(L, "v1.5.1");
        lua_setglobal(L, "SM64COOPDX_VERSION");
        lua_pushliteral(L, "v");
        lua_setglobal(L, "VERSION_TEXT");
        lua_pushinteger(L, 42);
        lua_setglobal(L, "VERSION_NUMBER");
        lua_pushinteger(L, 1);
        lua_setglobal(L, "MINOR_VERSION_NUMBER");
        lua_pushstring(L, program_version.c_str());
        lua_setglobal(L, "B3313_RECOMPILED_VERSION");
        lua_pushstring(L, game_word().c_str());
        lua_setglobal(L, "B3313_GAME");
    }

    int panic(lua_State* L) {
        const char* text = lua_tostring(L, -1);
        say(std::string{ "Lua stopped the program: " } + (text != nullptr ? text : "an error outside any call"), true);
        return 0; // and Lua ends the program
    }

    void call_event(Event event, int arguments, void (*between)() = nullptr);
    void call_event_of(Event event, size_t mod, int arguments);

    // --- A session's sync tables (lua_net.h) ---

    // What a mod is shared by: the SHA-256 of each of its files, by its path in the mod, its length and its bytes, so
    // that two games share a mod only if they run it as the same files.
    std::array<uint8_t, 32> hash_of(const modlist::Mod& mod) {
        a2ae_lua::Sha256 hash;
        for (const std::string& name : mod.all_files) {
            const std::string bytes = modlist::read(mod, name).value_or(std::string{});
            hash.add(name);
            std::string length(9, '\0'); // a zero to end the name, then the length in eight bytes, high byte first
            for (size_t i = 0; i < 8; i++) {
                length[8 - i] = static_cast<char>(static_cast<uint64_t>(bytes.size()) >> (8 * i));
            }
            hash.add(length);
            hash.add(bytes);
        }
        return hash.finish();
    }

    void push_mario(int index) {
        const uint32_t size = data::types[type_mario].size;
        push_struct(state, type_mario, index == 0 ? mario_states : spare_begin + static_cast<uint32_t>(index) * size);
    }

    // --- The others' Marios beyond what the session shows (net::Mario) ---

    // Each field the others are told, where it lies in the record (big-endian; a float as its bits). The action and the
    // last action each have two bytes more, at `ref`: a mod's own action is told by the session's number for the mod
    // and its place among the mod's actions, no_ref for one of the game's own.
    struct MarioField {
        const char* name;
        uint32_t within; // past the field's own start, for an element of `vel`
        uint8_t at;
        uint8_t size;
        uint8_t ref;
    };
    constexpr uint8_t no_ref = 0xFF;
    constexpr uint8_t lost_ref = 0xFE; // a mod's action that the session does not share, which the others lack
    constexpr std::array<MarioField, 13> mario_fields{ {
        { "action", 0, 0, 4, 26 },
        { "prevAction", 0, 4, 4, 44 },
        { "actionArg", 0, 8, 4, no_ref },
        { "flags", 0, 12, 4, no_ref },
        { "actionState", 0, 16, 2, no_ref },
        { "actionTimer", 0, 18, 2, no_ref },
        { "input", 0, 20, 2, no_ref },
        { "intendedYaw", 0, 22, 2, no_ref },
        { "invincTimer", 0, 24, 2, no_ref },
        { "vel", 0, 28, 4, no_ref },
        { "vel", 4, 32, 4, no_ref },
        { "vel", 8, 36, 4, no_ref },
        { "forwardVel", 0, 40, 4, no_ref },
    } };

    // The newest each other player's game told, and the frame it came at: a Mario not told of for this long is shown a
    // mod as one doing nothing, as he may have left.
    struct HeardMario {
        net::Mario mario{};
        uint32_t frame = 0;
        bool heard = false;
        bool written = false; // what was heard is in the Mario, to be put back to zeros once it is not
    };
    std::array<HeardMario, max_players> heard_marios{};
    uint32_t mario_frames = 0;
    constexpr uint32_t mario_fresh_frames = 15;
    constexpr uint32_t mario_send_every = 3; // ten times a second at the game's thirty frames

    std::pair<uint8_t, uint8_t> action_ref(uint32_t action) {
        if ((action & custom_action_flag) == 0) {
            return { no_ref, 0 };
        }
        const auto at = action_allocated.find(action);
        const std::optional<uint8_t> number = at == action_allocated.end() ? std::nullopt : net::session_number(at->second.first);
        return number ? std::make_pair(*number, at->second.second) : std::make_pair(lost_ref, uint8_t{ 0 });
    }

    // This game's number for an action another told: a mod's own by this game's allocation for the same mod, or none.
    uint32_t local_action(uint32_t told, uint8_t mod, uint8_t place) {
        if (mod == no_ref) {
            return (told & custom_action_flag) == 0 ? told : 0;
        }
        const std::optional<size_t> local = mod == lost_ref ? std::nullopt : net::mod_numbered(mod);
        const auto own = local ? actions_of_mod.find(*local) : actions_of_mod.end();
        return own != actions_of_mod.end() && place < own->second.size() ? own->second[place] : 0;
    }

    // Sends this game's Mario now and then, and writes into each other player's Mario what their game last told, or
    // nothing for one not here or not heard from lately.
    void trade_marios() {
        mario_frames++;
        const uint32_t size = data::types[type_mario].size;
        static const uint32_t mario_obj = offset_of("MarioState", "marioObj");
        // Each field's place in a MarioState, looked up once.
        static const std::array<uint32_t, mario_fields.size()> offsets = [] {
            std::array<uint32_t, mario_fields.size()> found{};
            for (size_t i = 0; i < mario_fields.size(); i++) {
                found[i] = offset_of("MarioState", mario_fields[i].name) + mario_fields[i].within;
            }
            return found;
        }();
        if (mario_frames % mario_send_every == 0) {
            net::Mario own{};
            for (size_t f = 0; f < mario_fields.size(); f++) {
                const MarioField& field = mario_fields[f];
                const uint32_t address = mario_states + offsets[f];
                const uint32_t value = field.size == 4 ? read_u32(address) : read_u16(address);
                for (uint8_t i = 0; i < field.size; i++) {
                    own[field.at + i] = static_cast<uint8_t>(value >> (8 * (field.size - 1 - i)));
                }
                if (field.ref != no_ref) {
                    const auto [mod, place] = action_ref(value);
                    own[field.ref] = mod;
                    own[field.ref + 1] = place;
                }
            }
            net::send_mario(own);
        }
        for (int index = 1; index <= puppet_count; index++) {
            const uint32_t mario = spare_begin + static_cast<uint32_t>(index) * size;
            HeardMario& heard = heard_marios[static_cast<size_t>(index)];
            const bool shown = read_u32(mario + mario_obj) != 0 && heard.heard && mario_frames - heard.frame <= mario_fresh_frames;
            // Zeros once when it stops being shown, not every frame: alone, what a mod writes there stays.
            if (!shown && !heard.written) {
                continue;
            }
            heard.written = shown;
            for (size_t f = 0; f < mario_fields.size(); f++) {
                const MarioField& field = mario_fields[f];
                uint32_t value = 0;
                if (shown) {
                    for (uint8_t i = 0; i < field.size; i++) {
                        value = value << 8 | heard.mario[field.at + i];
                    }
                    if (field.ref != no_ref) {
                        value = local_action(value, heard.mario[field.ref], heard.mario[field.ref + 1]);
                    }
                }
                const uint32_t address = mario + offsets[f];
                if (field.size == 4) {
                    write_u32(address, value);
                } else {
                    write_u16(address, static_cast<uint16_t>(value));
                }
            }
        }
    }

    void run_chat_command(const std::string& line); // events.inc

    class SessionListener final : public net::Listener {
    public:
        void changed(size_t mod, int which, const net::Path& path, const net::Value& old, const net::Value& now) override {
            lua_State* L = state;
            const int top = lua_gettop(L);
            lua_getfield(L, LUA_REGISTRYINDEX, sync_hooks_key);
            if (lua_rawgeti(L, -1, static_cast<lua_Integer>(mod)) == LUA_TTABLE &&
                lua_getfield(L, -1, net::hook_key(which, path).c_str()) == LUA_TTABLE) {
                lua_getfield(L, -1, "func");
                lua_getfield(L, -2, "tag");
                // A table that was or is there is given as nil: the prelude's tables are not made from here.
                push_net_value(L, old.kind == net::ValueKind::Table ? net::Value{} : old);
                push_net_value(L, now.kind == net::ValueKind::Table ? net::Value{} : now);
                call(L, 3, 0, "a sync table's hook");
            }
            lua_settop(L, top);
        }
        void joined(size_t mod, int index) override {
            push_mario(index);
            call_event_of(ON_PLAYER_CONNECTED, mod, 1);
        }
        void left(size_t mod, int index) override {
            push_mario(index);
            call_event_of(ON_PLAYER_DISCONNECTED, mod, 1);
        }
        void valid(size_t mod) override {
            ::say(loaded.at(mod).info.name + " is shared with the session");
            call_event_of(JOINED_GAME, mod, 0);
            call_event_of(ON_SYNC_VALID, mod, 0);
        }
        void received(size_t mod, const net::Entries& entries) override {
            lua_State* L = state;
            lua_createtable(L, 0, static_cast<int>(entries.size()));
            for (const auto& [key, value] : entries) {
                push_net_key(L, key);
                push_net_value(L, value);
                lua_rawset(L, -3);
            }
            call_event_of(ON_PACKET_RECEIVE, mod, 1);
        }
        void mario(int index, const net::Mario& mario) override {
            if (index > 0 && index < max_players) {
                HeardMario& heard = heard_marios[static_cast<size_t>(index)];
                heard.mario = mario;
                heard.frame = mario_frames;
                heard.heard = true;
            }
        }
        void say(const std::string& line) override {
            ::say(line);
        }
        void chat_line(const net::ChatLine& line) override {
            overlay::chat_line(line);
        }
        void chat_view(const net::ChatView& view) override {
            overlay::chat_view(view);
        }
        void notice(const net::Notice& notice) override {
            overlay::notice(notice);
        }
        void chat_command(const std::string& line) override {
            run_chat_command(line);
        }
        void players(const net::Players& players) override {
            session_players = players;
            overlay::players(players);
        }
        void menu_lists(const net::MenuLists& lists) override {
            overlay::session_lists(lists);
        }
        void menu_state(const net::MenuState& state) override {
            overlay::session_state(state);
        }
        void chat_ended() override {
            session_players.reset();
            overlay::chat_ended();
        }
    };
    SessionListener session_listener;
    // No mod runs, so there is no Lua state, and the session's chat is drawn all the same, sm64coopdx's way.
    bool chat_alone = false;

    void start(uint8_t* rdram) {
        game_rdram = rdram;
        // The chat and the popups are drawn in the game's own font, read from the player's ROM, which the bridge names.
        if (const char* rom = getenv("B3313_SM64_ROM"); rom != nullptr && *rom != '\0') {
            if (std::string why; !a2ae_lua::game_font::load(rom, why)) {
                say("The chat is drawn in the mods' font: " + why);
            }
        }
        const std::vector<modlist::Mod> mods = modlist::find();
        if (mods.empty()) {
            // No mods: no Lua state at all, and only the session's chat if there is a session.
            net::start(session_listener);
            chat_alone = true;
            return;
        }
        storage_folder = modlist::folder().parent_path() / "lua-storage";
        log_file.open(modlist::folder() / "log.txt", std::ios::trunc);

        // The players this game has none of: Marios and controllers of zeros.
        std::memset(rdram + (spare_begin - 0x80000000U), 0, spare_end - spare_begin);

        state = lua_newstate(allocate, nullptr);
        if (state == nullptr) {
            say("Lua could not start, so no mod runs", true);
            return;
        }
        lua_State* L = state;
        lua_atpanic(L, panic);
        for (const auto& [name, open] : std::initializer_list<std::pair<const char*, lua_CFunction>>{
                 { "_G", luaopen_base },
                 { LUA_MATHLIBNAME, luaopen_math },
                 { LUA_STRLIBNAME, luaopen_string },
                 { LUA_TABLIBNAME, luaopen_table },
                 { LUA_COLIBNAME, luaopen_coroutine },
                 { LUA_UTF8LIBNAME, luaopen_utf8 },
             }) {
            luaL_requiref(L, name, open, 1);
            if (lua_istable(L, -1) && std::strcmp(name, "_G") != 0) {
                keep_lua_names(L, name);
            }
            lua_pop(L, 1);
        }
        static const luaL_Reg meta[] = {
            { "__index", cobject_index }, { "__newindex", cobject_newindex }, { "__eq", cobject_eq },
            { "__len", cobject_len },     { "__tostring", cobject_tostring }, { nullptr, nullptr },
        };
        lua_newtable(L);
        push_field_tables(L);
        luaL_setfuncs(L, meta, 1);
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable"); // a mod is told there is none, and so cannot call these itself
        cobject_meta_identity = lua_topointer(L, -1);
        cobject_meta = luaL_ref(L, LUA_REGISTRYINDEX);
        // The tables kept only while a mod holds what is in them: the structs' userdata, each function's mod, and the
        // tables sealed.
        for (const auto& [mode, key] : std::initializer_list<std::pair<const char*, const char*>>{
                 { "v", nullptr }, { "k", owners_key }, { "k", sealed_key } }) {
            lua_newtable(L);
            lua_newtable(L);
            lua_pushstring(L, mode);
            lua_setfield(L, -2, "__mode");
            lua_setmetatable(L, -2);
            if (key == nullptr) {
                cobject_cache = luaL_ref(L, LUA_REGISTRYINDEX);
            } else {
                lua_setfield(L, LUA_REGISTRYINDEX, key);
            }
        }
        for (const char* key : { custom_fields_key, custom_values_key, environments_key, loaded_key }) {
            lua_newtable(L);
            lua_setfield(L, LUA_REGISTRYINDEX, key);
        }
        // Set before any mod runs, so that every coroutine a mod makes has it too.
        lua_sethook(L, watch, LUA_MASKCOUNT, watch_every);
        b3313_lua_pattern_check = pattern_check;

        type_mario = type_index("MarioState");
        type_object = type_index("Object");
        type_controller = type_index("Controller");
        type_lakitu = type_index("LakituState");
        type_hud = type_index("HudDisplay");
        type_vec3f = type_index("Vec3f");
        type_surface = type_index("Surface");
        surface_layout_known = false;
        object_offsets = {
            offset_of("Object", "behavior"),  offset_of("Object", "curBhvCommand"), offset_of("Object", "bhvStackIndex"),
            offset_of("Object", "activeFlags"), offset_of("Object", "unused1"),     offset_of("Object", "oPosX"),
            offset_of("Object", "oPosY"),     offset_of("Object", "oPosZ"),
            offset_of("Object", "header") + offset_of("ObjectNode", "gfx") + offset_of("GraphNodeObject", "sharedChild"),
        };
        mario_action_offset = offset_of("MarioState", "action");
        recomp::overlays::add_loaded_function(static_cast<int32_t>(init_shim), init_shim_native);
        recomp::overlays::add_loaded_function(static_cast<int32_t>(loop_shim), loop_shim_native);
        register_functions(L);
        make_globals(L);
        if (luaL_dostring(L, prelude) != LUA_OK) {
            say(std::string{ "the prelude: " } + lua_tostring(L, -1), true);
            lua_pop(L, 1);
        }
        lua_getglobal(L, "_b3313_make_sync");
        make_sync = luaL_ref(L, LUA_REGISTRYINDEX);
        lua_pushnil(L);
        lua_setglobal(L, "_b3313_make_sync");
        set_versions(L);
        mark_path = modlist::folder() / mark_name;
        const Stopped stopped = read_mark(mark_path);
        for (const std::string& trouble : modlist::session_troubles()) {
            say(trouble, true);
        }
        overlay::set_mods(choose_mods(mods, stopped));
        make_active_mods(L);
        seal(L);
        mods_thread = std::this_thread::get_id();
        if (loaded.size() > 1) {
            leave_mark();
        }
        for (size_t number = 1; number < loaded.size(); number++) {
            net::add_mod(number, loaded[number].info.id, hash_of(loaded[number].info));
        }
        for (size_t number = 1; number < loaded.size(); number++) {
            load_mod(L, loaded[number].info);
        }
        lua_pushnil(L);
        lua_setfield(L, LUA_REGISTRYINDEX, "b3313.current_mod");
        call_event(ON_MODS_LOADED, 0);
        net::start(session_listener);
        constexpr const char* opens = "Escape, or L while paused, opens the menu";
        if (stopped.before) {
            const std::string when = when_it_stopped(stopped);
            say("The game stopped last time" + when + ", so no mod runs this time");
            overlay::message("The game stopped last time" + when + ", so no mod runs this time. " + opens +
                             ": those switched on run at the next start.");
            return;
        }
        const size_t count = loaded.size() - 1;
        overlay::message(std::to_string(count) + (count == 1 ? " mod is" : " mods are") + " loaded. " + opens + ".");
    }
