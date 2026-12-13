// The other players, Mario's actions in Lua and sm64coopdx's own functions.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- The other players of an Extended Multiplayer session ---

    // Extended Multiplayer's game code keeps a copy of each other player's state, as its bridge last wrote it whole,
    // beside the object it draws them with (struct PuppetRuntime at MP_PRIVATE_ADDR, in that project's
    // Multiplayer/mailbox.h and puppet.c). A mod is shown them as sm64coopdx shows its other players: gMarioStates[1]
    // to [15] and gNetworkPlayers of the same numbers. They are to read: nothing a mod writes to them reaches the
    // other player's game. The places are those of the mailbox's version below; with another, or with no bridge
    // there, a mod sees nobody.
    constexpr uint32_t mailbox = 0x807C0200;       // MP_MAILBOX_ADDR: its mark, its version, the bridge's lease
    constexpr uint32_t mailbox_mark = 0x42334D50;  // "B3MP"
    constexpr uint32_t mailbox_version = 25;
    constexpr uint32_t mailbox_people = mailbox + 0x5170; // struct MpPeople
    constexpr uint32_t mailbox_players = mailbox + 0xD8;  // the remote slots, struct MpPlayerSlot each
    constexpr uint32_t mailbox_slot_size = 0x80;
    constexpr uint32_t people_local_name = 0x14;
    constexpr uint32_t people_names = 0x28;
    constexpr uint32_t name_bytes = 20;
    constexpr uint32_t puppets = 0x807D0100; // MP_PRIVATE_ADDR: for each, its object's address and its slot
    constexpr uint32_t puppet_size = 0x84;
    constexpr int puppet_count = 15;
    // struct MpPlayerSlot
    constexpr uint32_t slot_active = 0x00;
    constexpr uint32_t slot_area = 0x01;
    constexpr uint32_t slot_level = 0x02;
    constexpr uint32_t slot_pos = 0x04;
    constexpr uint32_t slot_angle = 0x10;
    constexpr uint32_t slot_health = 0x22; // 0 for not told, else one more than the power meter's wedges

    bool in_session() {
        return read_u32(mailbox) == mailbox_mark && read_u32(mailbox + 4) == mailbox_version && read_u32(mailbox + 8) != 0;
    }

    // The slot of sm64coopdx's player of that number (1 to 15), or 0 if nobody is in it.
    uint32_t player_slot(lua_Integer index) {
        if (index < 1 || index > puppet_count || !in_session()) {
            return 0;
        }
        const uint32_t slot = puppets + static_cast<uint32_t>(index - 1) * puppet_size + 4;
        return read_u8(slot + slot_active) != 0 ? slot : 0;
    }

    // That player's health as their bridge told it: 0 for not told, else one more than their power meter's wedges.
    // Read from the mailbox, as the game copies a slot into its puppet only up to the fields it uses, before this one.
    uint8_t told_health(lua_Integer index) {
        return read_u8(mailbox_players + static_cast<uint32_t>(index - 1) * mailbox_slot_size + slot_health);
    }

    // Whether that player is in this game's level and area, where the game draws them.
    bool player_is_here(lua_Integer index) {
        if (index == 0) {
            return true;
        }
        const uint32_t slot = player_slot(index);
        return slot != 0 && read_u16(slot + slot_level) == read_u16(curr_level) &&
               read_u8(slot + slot_area) == static_cast<uint8_t>(read_u16(curr_area_index));
    }

    // Who is in the session as the bridge gives it while this game draws the players itself (lua_net.h's Players), when
    // it writes no names of the others into the mailbox.
    std::optional<net::Players> session_players;

    std::string player_name(lua_Integer index) {
        if (session_players.has_value() && index >= 0 && index <= puppet_count) {
            const uint8_t slot = index == 0 ? net::own_slot : static_cast<uint8_t>(index - 1);
            const auto& rows = session_players->rows;
            const auto row = std::find_if(rows.begin(), rows.end(), [slot](const net::Player& player) { return player.slot == slot; });
            if (row != rows.end() && (index == 0 || player_slot(index) != 0)) {
                return row->name;
            }
        }
        if (index == 0) {
            const std::string name = in_session() ? read_string(mailbox_people + people_local_name) : "";
            return name.empty() ? "Mario" : name;
        }
        return player_slot(index) != 0
                   ? read_string(mailbox_people + people_names + static_cast<uint32_t>(index - 1) * name_bytes)
                   : "";
    }

    // The Mario a mod is shown for a player it does not see: one of zeros for each index, after those kept for the
    // other players (and well before the controllers, at 0x8000).
    uint32_t hidden_mario(lua_Integer index) {
        return spare_begin + static_cast<uint32_t>(max_players + index) * data::types[type_mario].size;
    }

    // Once a frame: the other players who are here are written into the Marios kept for them, with the objects the
    // game draws them with; one who is not here is a Mario with no object.
    void mirror_players() {
        static const uint32_t pos = offset_of("MarioState", "pos");
        static const uint32_t face_angle = offset_of("MarioState", "faceAngle");
        static const uint32_t health = offset_of("MarioState", "health");
        static const uint32_t mario_obj = offset_of("MarioState", "marioObj");
        constexpr uint16_t full_health = 0x880;
        const uint32_t size = data::types[type_mario].size;
        for (int index = 1; index <= puppet_count; index++) {
            const uint32_t mario = spare_begin + static_cast<uint32_t>(index) * size;
            const uint32_t slot = player_slot(index);
            const uint32_t object = slot != 0 && player_is_here(index) ? read_u32(slot - 4) : 0;
            if (object == 0 || read_u16(object + object_offsets.active) == 0) {
                write_u32(mario + mario_obj, 0);
                continue;
            }
            for (uint32_t axis = 0; axis < 3; axis++) {
                write_u32(mario + pos + 4 * axis, read_u32(slot + slot_pos + 4 * axis));
                write_u16(mario + face_angle + 2 * axis, read_u16(slot + slot_angle + 2 * axis));
            }
            // One more than the wedges of their power meter, or nothing told (0, or what no bridge writes).
            constexpr uint8_t most_told = 9;
            const uint8_t told = told_health(index);
            write_u16(mario + health, told == 0 || told > most_told ? full_health : static_cast<uint16_t>((told - 1) << 8));
            write_u32(mario + mario_obj, object);
        }
        // The Marios shown a mod for the players it does not see stay zeros, whatever a mod wrote into one.
        std::memset(game_rdram + (hidden_mario(1) - 0x80000000U), 0, static_cast<size_t>(puppet_count) * size);
    }

    size_t innermost_mod(lua_State* L, int level);

    // Whether the mod that asks sees the player at `index`: by the session's mod tables once they are its own (only a
    // player whose game runs the mod, lua_net.h's sees), else as the game shows the session.
    bool mod_sees(lua_State* L, lua_Integer index) {
        if (index == 0) {
            return true;
        }
        const std::optional<bool> sees = net::sees(innermost_mod(L, 1), static_cast<int>(index));
        return sees.value_or(player_slot(index) != 0);
    }

    // --- Stopping the game's function, and Mario's actions in Lua ---

    // Set by a hook at a function's entry to have the function skipped: the generated code returns when it is set as
    // the hook comes back (live_recomp.cpp gives the generator its address, and clears it before every hook).
    uint8_t skip_flag = 0;

    // Has the hooked function return `value` without running.
    void skip_function_with(recomp_context* ctx, uint32_t value) {
        ctx->r2 = reg(value);
        skip_flag = 1;
    }

    // hook_mario_action's functions for an action, in the order they were given: those called in place of the game's
    // code for the action, and those called in place of the game's gravity while Mario is in it.
    struct ActionHooks {
        std::vector<int> every_frame;
        std::vector<int> gravity;
    };
    std::map<uint32_t, ActionHooks> action_hooks;
    // How often the game has run one of its groups' functions for Mario this frame. It does so again whenever an
    // action gives way to another, a few times at most; a mod that refuses the change the action asks for every
    // time would have it go round for good, so past this many the frame's actions are ended.
    int action_rounds = 0;
    constexpr int action_rounds_most = 64;
    constexpr uint32_t custom_action_flag = 0x40000000; // sm64coopdx's ACT_FLAG_CUSTOM_ACTION
    constexpr uint32_t custom_action_index_bits = 0x3F;
    constexpr uint32_t action_group_bits = 0x1C0;
    constexpr uint32_t action_group_shift = 6;
    std::array<uint32_t, (action_group_bits >> action_group_shift) + 1> allocated_actions{};
    // Each mod's actions in the order it allocated them, and each action's mod and place there: games running other mods
    // number an action otherwise, so the others are told it by the mod and its place (trade_marios).
    std::map<size_t, std::vector<uint32_t>> actions_of_mod;
    std::map<uint32_t, std::pair<size_t, uint8_t>> action_allocated;

    // allocate_mario_action(flags): a new action's number, the flags with an index of its own in its group, as
    // sm64coopdx counts them.
    int l_allocate_mario_action(lua_State* L) {
        const auto flags = static_cast<uint32_t>(to_integer(L, 1));
        uint32_t& used = allocated_actions.at((flags & action_group_bits) >> action_group_shift);
        if (used > custom_action_index_bits) {
            complain(place(L) + "allocate_mario_action: a group of actions has room for 64 new ones");
            lua_pushinteger(L, 0);
            return 1;
        }
        const uint32_t action = (flags & ~custom_action_index_bits) | custom_action_flag | used++;
        std::vector<uint32_t>& own = actions_of_mod[innermost_mod(L, 1)];
        if (own.size() <= UINT8_MAX) {
            action_allocated[action] = { innermost_mod(L, 1), static_cast<uint8_t>(own.size()) };
            own.push_back(action);
        }
        lua_pushinteger(L, action);
        return 1;
    }

    // hook_mario_action(action, function or { every_frame = function, gravity = function }, interaction type).
    int l_hook_mario_action(lua_State* L) {
        const auto action = static_cast<uint32_t>(to_integer(L, 1));
        if (action == 0 || (!lua_istable(L, 2) && !lua_isfunction(L, 2))) {
            complain(place(L) + "hook_mario_action: it takes an action and a function, or a table of functions");
            return 0;
        }
        ActionHooks& hooks = action_hooks[action];
        const auto keep = [L](std::vector<int>& kept) {
            if (lua_isfunction(L, -1)) {
                kept.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
            } else {
                lua_pop(L, 1);
            }
        };
        if (lua_istable(L, 2)) {
            lua_getfield(L, 2, "every_frame");
            keep(hooks.every_frame);
            lua_getfield(L, 2, "gravity");
            keep(hooks.gravity);
        } else {
            lua_pushvalue(L, 2);
            keep(hooks.every_frame);
        }
        if (!lua_isnoneornil(L, 3)) {
            complain("hook_mario_action: what an action does to what Mario touches (its third argument) is not taken up here");
        }
        return 0;
    }

    // What one of an action's functions said, by sm64coopdx's meanings of what it returns.
    enum class Answer : uint8_t {
        NotMine, // -1: the next function for the action is asked, and after the last the game's own code runs
        Done,    // nothing, false or 0: the action's frame is done
        Again,   // true or a number over 0: the game is to look at Mario's action again this frame
    };

    // The answer on the stack's top, which it takes off.
    Answer action_answer(lua_State* L) {
        Answer answer = Answer::Done;
        if (lua_isboolean(L, -1)) {
            answer = lua_toboolean(L, -1) != 0 ? Answer::Again : Answer::Done;
        } else if (lua_isnumber(L, -1) != 0) {
            const lua_Number number = lua_tonumber(L, -1);
            if (number == -1) {
                answer = Answer::NotMine;
            } else if (number > 0) {
                answer = Answer::Again;
            } else if (number < 0) {
                complain("a Mario action's function returned a number under 0 that is not -1");
            }
        }
        lua_pop(L, 1);
        return answer;
    }

    // Asks an action's functions in the order they were given, until one takes the frame as its own. One that fails
    // is passed over.
    Answer ask_action_hooks(lua_State* L, const std::vector<int>& hooks, uint32_t m, const char* what) {
        for (const int hook : hooks) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, hook);
            push_struct(L, type_mario, m);
            if (call(L, 1, 1, what)) {
                if (const Answer answer = action_answer(L); answer != Answer::NotMine) {
                    return answer;
                }
            }
        }
        return Answer::NotMine;
    }

    // What the game does before its code for an action of each group, which sm64coopdx still does before a mod's
    // function for one: the checks that end any action of the group (into water, squished, into a wind), the
    // quicksand under Mario, and the sound of a long fall. In the order of the groups' hooks.
    struct GroupChecks {
        const char* cancels;
        float quicksand; // how fast Mario sinks in the group's actions; 0 where the game does not ask
        bool far_fall_sound;
    };
    constexpr GroupChecks group_checks[] = {
        { "check_common_stationary_cancels", 0.5F, false }, { "check_common_moving_cancels", 0.25F, false },
        { "check_common_airborne_cancels", 0, true },       { "check_common_submerged_cancels", 0, false },
        { nullptr, 0, false },                              { "check_common_automatic_cancels", 0, false },
        { "check_common_object_cancels", 0.5F, false },
    };

    // Runs a group's checks, and says whether one of them gave Mario another action.
    bool game_checks_cancel(size_t group, uint32_t m) {
        const GroupChecks& checks = group_checks[group];
        const auto asks = [m](const char* name, const float* sinking) {
            const int32_t address = a2ae_live::function_address(name);
            if (address == 0) {
                return false;
            }
            GameCall call;
            call.integer(m);
            if (sinking != nullptr) {
                call.number(*sinking);
            }
            call.run(address);
            return call.result_integer != 0;
        };
        if (checks.cancels != nullptr && asks(checks.cancels, nullptr)) {
            return true;
        }
        if (checks.quicksand != 0 && asks("mario_update_quicksand", &checks.quicksand)) {
            return true;
        }
        if (checks.far_fall_sound) {
            asks("play_far_fall_sound", nullptr);
        }
        return false;
    }

    // --- sm64coopdx's own functions ---

    int l_hook_event(lua_State* L) {
        // As in sm64coopdx, a hook that cannot be taken is said and the mod goes on: a mod written for a later
        // sm64coopdx may name an event this program has not heard of, which is nil here.
        const lua_Integer event = lua_isinteger(L, 1) != 0 ? lua_tointeger(L, 1) : -1;
        if (event < 0 || event >= EVENT_COUNT || !lua_isfunction(L, 2)) {
            complain(place(L) + "hook_event: it takes an event this program knows and a function, and was given others");
            return 0;
        }
        lua_pushvalue(L, 2);
        callbacks.at(static_cast<size_t>(event)).push_back(luaL_ref(L, LUA_REGISTRYINDEX));
        if (std::find(std::begin(events_called), std::end(events_called), event) == std::end(events_called)) {
            complain(std::string{ event_names[event] } + " is hooked, and nothing here calls it yet");
            note_missing(L, event_names[event]);
        }
        return 0;
    }

    // Registered and not yet called by anything: said once, so that a mod's writer knows.
    int l_not_yet(lua_State* L) {
        complain(std::string{ lua_tostring(L, lua_upvalueindex(1)) } + " does nothing here yet");
        note_missing(L, lua_tostring(L, lua_upvalueindex(1)));
        return 0;
    }

    int l_define_custom_obj_fields(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        lua_getfield(L, LUA_REGISTRYINDEX, custom_fields_key);
        lua_pushnil(L);
        while (lua_next(L, 1) != 0) {
            lua_pushvalue(L, -2);
            lua_pushboolean(L, 1);
            lua_rawset(L, -5);
            lua_pop(L, 1);
        }
        return 0;
    }

    int l_chat_message(lua_State* L) {
        say(std::string{ "chat: " } + luaL_checkstring(L, 1));
        overlay::message(lua_tostring(L, 1));
        return 0;
    }

    // djui_popup_create(message, lines): the lines only size sm64coopdx's box.
    int l_popup(lua_State* L) {
        say(std::string{ "popup: " } + luaL_checkstring(L, 1));
        overlay::popup(lua_tostring(L, 1));
        return 0;
    }

    int l_log(lua_State* L) {
        say(luaL_tolstring(L, 1, nullptr));
        return 0;
    }

    int l_print(lua_State* L) {
        std::string line;
        for (int i = 1; i <= lua_gettop(L); i++) {
            line += (i > 1 ? "\t" : "");
            line += luaL_tolstring(L, i, nullptr);
            lua_pop(L, 1);
        }
        say(line);
        return 0;
    }

    int l_true(lua_State* L) {
        lua_pushboolean(L, 1);
        return 1;
    }

    int l_false(lua_State* L) {
        lua_pushboolean(L, 0);
        return 1;
    }

    int l_same_index(lua_State* L) {
        lua_pushinteger(L, luaL_checkinteger(L, 1));
        return 1;
    }

    int l_connected_count(lua_State* L) {
        lua_Integer count = 1;
        for (int index = 1; index <= puppet_count; index++) {
            count += mod_sees(L, index) ? 1 : 0;
        }
        lua_pushinteger(L, count);
        return 1;
    }

    int l_is_game_paused(lua_State* L) {
        lua_pushboolean(L, static_cast<int16_t>(read_u16(play_mode)) == play_mode_paused);
        return 1;
    }

    int l_get_global_timer(lua_State* L) {
        lua_pushinteger(L, read_u32(global_timer));
        return 1;
    }

    int l_get_time(lua_State* L) {
        lua_pushinteger(L, static_cast<lua_Integer>(time(nullptr)));
        return 1;
    }

    int l_get_current_save_file_num(lua_State* L) {
        lua_pushinteger(L, static_cast<int16_t>(read_u16(curr_save_file)));
        return 1;
    }

    // The game keeps sines in a table by the angle's top bits; a mod gets the same to within its steps.
    int l_sins(lua_State* L) {
        lua_pushnumber(L, std::sin(static_cast<double>(static_cast<int16_t>(to_integer(L, 1))) * 3.14159265358979323846 / 32768.0));
        return 1;
    }

    int l_coss(lua_State* L) {
        lua_pushnumber(L, std::cos(static_cast<double>(static_cast<int16_t>(to_integer(L, 1))) * 3.14159265358979323846 / 32768.0));
        return 1;
    }

    int l_is_player_active(lua_State* L) {
        const CObject* m = to_cobject(L, 1);
        bool active = m != nullptr && m->address == mario_states;
        if (m != nullptr && m->address >= spare_begin && m->address < spare_end) {
            active = player_is_here((m->address - spare_begin) / data::types[type_mario].size);
        }
        lua_pushinteger(L, active ? 1 : 0);
        return 1;
    }

    int l_local_mario(lua_State* L) {
        push_struct(L, type_mario, mario_states);
        return 1;
    }

    int l_nothing(lua_State* /*L*/) {
        return 0;
    }
