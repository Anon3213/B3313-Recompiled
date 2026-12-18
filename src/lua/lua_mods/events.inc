// Events: what the game's hooks call in the mods.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- Events ---

    // How the answers of an event's callbacks come to one, as sm64coopdx has it for each event: the last answer of
    // the kind the event takes, every callback having been called, or the first, which ends the calling.
    enum class Wins : uint8_t { Last, First };

    // Calls an event's callbacks in the order they were hooked, with the arguments on the stack's top, which it takes
    // off. An answer of the Lua type `wanted` is left on the stack, and true returned; with LUA_TNONE none is looked
    // for. `between` is called before each callback and after the last.
    bool call_event_for_result(Event event, int arguments, int wanted, Wins wins, void (*between)() = nullptr) {
        lua_State* L = state;
        const int first = lua_gettop(L) - arguments + 1;
        lua_pushnil(L);
        const int result = lua_gettop(L);
        bool have_result = false;
        // By their places: a callback may hook another, which is then called in this same round.
        for (size_t i = 0; i < callbacks.at(event).size(); i++) {
            if (between != nullptr) {
                between();
            }
            lua_rawgeti(L, LUA_REGISTRYINDEX, callbacks.at(event)[i]);
            for (int argument = 0; argument < arguments; argument++) {
                lua_pushvalue(L, first + argument);
            }
            if (!call(L, arguments, 1, event_names[event])) {
                continue;
            }
            if (wanted != LUA_TNONE && lua_type(L, -1) == wanted) {
                lua_replace(L, result);
                have_result = true;
                if (wins == Wins::First) {
                    break;
                }
            } else {
                lua_pop(L, 1);
            }
        }
        if (between != nullptr) {
            between();
        }
        if (have_result) {
            lua_copy(L, result, first);
            lua_settop(L, first);
        } else {
            lua_settop(L, first - 1);
        }
        return have_result;
    }

    void call_event(Event event, int arguments, void (*between)()) {
        call_event_for_result(event, arguments, LUA_TNONE, Wins::Last, between);
    }

    // Calls one mod's callbacks of an event, as what a session shares is told to each mod apart.
    void call_event_of(Event event, size_t mod, int arguments) {
        lua_State* L = state;
        const int first = lua_gettop(L) - arguments + 1;
        for (size_t i = 0; i < callbacks.at(event).size(); i++) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, callbacks.at(event)[i]);
            if (owner_of(L, -1) != mod) {
                lua_pop(L, 1);
                continue;
            }
            for (int argument = 0; argument < arguments; argument++) {
                lua_pushvalue(L, first + argument);
            }
            call(L, arguments, 0, event_names[event]);
        }
        lua_settop(L, first - 1);
    }

    bool heard(Event event) {
        return !callbacks.at(event).empty();
    }

    void push_local_mario() {
        push_struct(state, type_mario, mario_states);
    }

    // Calls an event that may refuse what the game is about to do, and says whether it was refused: the last
    // callback to answer true or false has the say.
    bool event_refuses(Event event, int arguments) {
        if (!call_event_for_result(event, arguments, LUA_TBOOLEAN, Wins::Last)) {
            return false;
        }
        const bool refused = lua_toboolean(state, -1) == 0;
        lua_pop(state, 1);
        return refused;
    }

    // A command line from the list over the game: the command's function is given what follows its name. A name no
    // mod gave is answered as sm64coopdx answers it, and a function that does not return true by what the mod says
    // of the command, which is how to use it.
    void run_chat_command(const std::string& line) {
        const size_t space = line.find(' ');
        const std::string name = line.substr(0, space);
        const size_t rest = space == std::string::npos ? std::string::npos : line.find_first_not_of(' ', space);
        auto found = chat_commands.find(name);
        if (found == chat_commands.end()) { // in other letter case, as the bridge takes it too
            found = std::find_if(chat_commands.begin(), chat_commands.end(), [&name](const auto& command) {
                return std::equal(name.begin(), name.end(), command.first.begin(), command.first.end(), [](unsigned char a, unsigned char b) {
                    return std::tolower(a) == std::tolower(b);
                });
            });
        }
        if (found == chat_commands.end()) {
            overlay::message("Unrecognized chat command. (/help)");
            return;
        }
        lua_State* L = state;
        lua_rawgeti(L, LUA_REGISTRYINDEX, found->second.callback);
        lua_pushstring(L, rest == std::string::npos ? "" : line.substr(rest).c_str());
        if (call(L, 1, 1, ("/" + name).c_str())) {
            if (!lua_isboolean(L, -1) || lua_toboolean(L, -1) == 0) {
                overlay::message("/" + name + " " + found->second.description);
            }
            lua_pop(L, 1);
        }
    }

    // The player pressed a mod menu's button or changed an element: its function is told, with the element's number
    // and, for all but a button, its new value.
    void menu_element_changed(const overlay::Element& element) {
        if (element.callback == LUA_NOREF) {
            return;
        }
        lua_State* L = state;
        lua_rawgeti(L, LUA_REGISTRYINDEX, element.callback);
        lua_pushinteger(L, element.index);
        switch (element.kind) {
        case overlay::Kind::Checkbox: lua_pushboolean(L, element.checked); break;
        case overlay::Kind::Slider: lua_pushinteger(L, static_cast<lua_Integer>(element.value)); break;
        case overlay::Kind::Inputbox: lua_pushstring(L, element.text.c_str()); break;
        default: lua_pushnil(L); break;
        }
        call(L, 2, 0, "a mod menu's element");
    }

    // The list's own sounds are the game's, as sm64coopdx's panels': played by the game's play_sound, and not asked
    // of ON_PLAY_SOUND, which is for the game's.
    bool own_sound = false;

    void list_sound(overlay::Sound sound) {
        // The menu's sounds, by include/sounds.h's numbers (US), with SOUND_STATUS_WAITING set as play_sound wants it.
        uint32_t id = 0;
        switch (sound) {
        case overlay::Sound::Choose: id = 0x70110081; break;     // SOUND_MENU_CLICK_FILE_SELECT
        case overlay::Sound::MessageIn: id = 0x70040081; break;  // SOUND_MENU_MESSAGE_APPEAR
        case overlay::Sound::MessageOut: id = 0x70050081; break; // SOUND_MENU_MESSAGE_DISAPPEAR
        case overlay::Sound::Popup: id = 0x70080081; break;      // SOUND_MENU_PINCH_MARIO_FACE
        }
        static const int32_t play_sound = a2ae_live::function_address("play_sound");
        if (play_sound == 0 || game_ctx == nullptr) {
            return;
        }
        own_sound = true;
        GameCall call;
        call.integer(id);
        call.integer(global_sound_source);
        call.run(play_sound);
        own_sound = false;
    }

    // The game as the list of players and the names over the others are drawn from it (lua_overlay.h's Scene): each
    // other player's state as the game keeps it beside the object that draws them, and the place over that object on
    // the screen where sm64coopdx puts a name: 100 over the head, which is about 130 over the feet, at his scale.
    overlay::Scene read_scene() {
        constexpr double name_over_feet = 230;
        constexpr double usual_fov = 45;
        constexpr lua_Integer mario_head = 52; // in main_hud_lut, after the times sign and the coin
        constexpr uint16_t render_active = 0x0001; // GRAPH_RENDER_ACTIVE, of a graph node's flags
        static const uint32_t gfx = offset_of("Object", "header") + offset_of("ObjectNode", "gfx");
        static const uint32_t active = offset_of("Object", "activeFlags");
        static const uint32_t node_flags = gfx + offset_of("GraphNodeObject", "node") + offset_of("GraphNode", "flags");
        static const uint32_t drawn_at = gfx + offset_of("GraphNodeObject", "pos");
        static const uint32_t scale = gfx + offset_of("GraphNodeObject", "scale");
        overlay::Scene scene;
        scene.level = static_cast<int16_t>(read_u16(curr_level));
        scene.area = static_cast<int16_t>(read_u16(curr_area_index));
        const auto half_tan = [](double degrees) { return std::tan(degrees * 3.14159265358979323846 / 360); };
        scene.fov_scale = static_cast<float>(half_tan(usual_fov) / half_tan(camera_fov()));
        scene.mario_head = hud_picture(0, mario_head);
        // The session's host may have turned the names off (the mailbox's MpPeople.settings, its first byte's 16, which a
        // bridge writes while it holds its lease).
        constexpr uint8_t no_name_tags = 16;
        if (read_u32(link::mailbox_addr + link::mailbox_bridge_lease_offset) != 0 &&
            (read_u8(link::mailbox_addr + link::mailbox_people_offset + link::people_settings_offset) & no_name_tags) != 0) {
            scene.name_tags = false;
        }
        for (int index = 1; index <= puppet_count; index++) {
            overlay::Seen& seen = scene.others.at(static_cast<size_t>(index - 1));
            const uint32_t slot = player_slot(index);
            if (slot == 0) {
                continue;
            }
            seen.in_game = true;
            seen.level = static_cast<int16_t>(read_u16(slot + link::player_slot_level_num_offset));
            seen.area = read_u8(slot + link::player_slot_area_index_offset);
            const uint32_t object = player_is_here(index) ? puppet_object(slot) : 0;
            if (object == 0 || read_u16(object + active) == 0 || (read_u16(object + node_flags) & render_active) == 0) {
                continue;
            }
            const uint32_t at = object + drawn_at;
            const double over = name_over_feet * read_f32(object + scale + 4);
            const std::optional<OnScreen> place = to_screen({ read_f32(at), read_f32(at + 4) + over, read_f32(at + 8) });
            // A place from the network may be anything: only a number, and on the screen, is drawn at.
            if (place.has_value() && place->depth > 0 && place->x >= 0 && place->x <= draw::screen_width &&
                place->y >= 0 && place->y <= draw::screen_height) {
                seen.on_screen = true;
                seen.x = static_cast<float>(place->x);
                seen.y = static_cast<float>(place->y);
                seen.depth = static_cast<float>(place->depth);
            }
        }
        return scene;
    }

    // The game's first controller as read this frame: the list of players is held up by its buttons, and while this
    // game draws the session's players, the game's own code is shown D-pad down as never held, so that its own list
    // never comes up. Neither the game nor B3313 uses that button in play.
    void take_list_button() {
        constexpr uint32_t buttons_down = 0x10;
        constexpr uint32_t buttons_pressed = 0x12;
        constexpr uint16_t d_down = 0x0400;
        overlay::list_input(read_u16(controllers + buttons_down));
        if (overlay::draws_players()) {
            write_u16(controllers + buttons_down, read_u16(controllers + buttons_down) & ~d_down);
            write_u16(controllers + buttons_pressed, read_u16(controllers + buttons_pressed) & ~d_down);
        }
    }

    const overlay::Handlers& list_handlers() {
        static const overlay::Handlers handlers{
            menu_element_changed,
            run_chat_command,
            switch_mod,
            list_sound,
            read_hud_art,
            [](char c) {
                const lua_Integer index = hud_index(c);
                const uint32_t picture = index >= 0 ? hud_picture(0, index) : 0;
                return picture != 0 ? to_virtual(picture) : 0;
            },
            read_scene,
        };
        return handlers;
    }

    // The game's first controller as it was read this frame (struct Controller: the stick as the controller gave
    // it, and after the stick as the game takes it, the buttons held).
    overlay::Pad read_pad() {
        constexpr uint32_t buttons_down = 0x10;
        return { read_u16(controllers + buttons_down), static_cast<int16_t>(read_u16(controllers)),
                 static_cast<int16_t>(read_u16(controllers + 2)),
                 static_cast<int16_t>(read_u16(play_mode)) == play_mode_paused };
    }

    // The game's three controllers as read this frame, with nothing pressed: struct Controller up to its buttons.
    void still_controllers() {
        constexpr uint32_t read_part = 0x14;
        // Found here, as type_controller is set only where mods run and the menu opens without any.
        static const uint32_t size = data::types[type_index("Controller")].size;
        for (uint32_t controller = 0; controller < 3; controller++) {
            for (uint32_t at = 0; at < read_part; at += 4) {
                write_u32(controllers + controller * size + at, 0);
            }
        }
    }

    // sm64coopdx's HAZARD_TYPE_* of the hazards hooked, in the order of their hooks: the lava floor, quicksand, wind
    // across in the air, wind upward, and wind across on the ground.
    constexpr lua_Integer hazard_types[] = { 1, 3, 4, 5, 4 };

    // Whether Mario is at the hazard the hooked function is for. The game calls most of these functions wherever he
    // is and looks at his floor inside; sm64coopdx asks a mod only at the hazard, so the same look is taken here. A
    // floor's type is its first two bytes in every version.
    bool at_hazard(size_t hook, uint32_t m) {
        static const uint32_t floor_at = offset_of("MarioState", "floor");
        static const uint32_t floor_height_at = offset_of("MarioState", "floorHeight");
        static const uint32_t pos_at = offset_of("MarioState", "pos");
        constexpr uint32_t riding_shell = 0x00010000; // ACT_FLAG_RIDING_SHELL
        constexpr float lava_reach = 10;
        constexpr int16_t horizontal_wind = 44; // SURFACE_HORIZONTAL_WIND
        constexpr int16_t vertical_wind = 56;   // SURFACE_VERTICAL_WIND
        // SURFACE_SHALLOW_QUICKSAND to SURFACE_MOVING_QUICKSAND, and SURFACE_INSTANT_MOVING_QUICKSAND
        constexpr int16_t first_quicksand = 33;
        constexpr int16_t last_quicksand = 39;
        constexpr int16_t instant_moving_quicksand = 45;
        const uint32_t floor = read_u32(m + floor_at);
        const auto type = static_cast<int16_t>(floor != 0 ? read_u16(floor) : 0);
        switch (hook) {
        case LavaBoostBegin:
            return (read_u32(m + mario_action_offset) & riding_shell) == 0 &&
                   read_f32(m + pos_at + 4) < read_f32(m + floor_height_at) + lava_reach;
        case QuicksandBegin: return (type >= first_quicksand && type <= last_quicksand) || type == instant_moving_quicksand;
        case VerticalWindBegin: return type == vertical_wind;
        default: return type == horizontal_wind;
        }
    }

    // ON_LEVEL_INIT and ON_WARP: (warp type, level, area, node, argument), from where the game was sent.
    void call_level_event(Event event) {
        lua_State* L = state;
        lua_pushinteger(L, read_u8(warp_dest));
        lua_pushinteger(L, static_cast<int16_t>(read_u16(curr_level)));
        lua_pushinteger(L, static_cast<int16_t>(read_u16(curr_area_index)));
        lua_pushinteger(L, read_u8(warp_dest + 3));
        lua_pushinteger(L, read_u32(warp_dest + 4));
        call_event(event, 5);
    }

    // An interaction handler's arguments, kept from its entry for its return, where a nested one may lie between.
    struct Interaction {
        uint32_t mario;
        uint32_t type;
        uint32_t object;
    };
    std::vector<Interaction> interactions;
    constexpr int stack_for_a_hook = 40;

    // With B3313_LUA_TIMES in the environment: every 300 frames, how long a frame spent in this layer (the mods'
    // functions, the hooks that call them and the drawing) and how many of its hooks a frame ran.
    class Timed {
    public:
        Timed() : outermost(depth++ == 0), begun(std::chrono::steady_clock::now()) {}
        Timed(const Timed&) = delete;
        Timed& operator=(const Timed&) = delete;
        ~Timed() {
            depth--;
            calls++;
            if (outermost) {
                spent += std::chrono::steady_clock::now() - begun;
            }
        }

        static void frame() {
            static const bool wanted = getenv("B3313_LUA_TIMES") != nullptr;
            constexpr int every = 300;
            if (wanted && ++frames == every) {
                std::array<char, 96> line{};
                std::snprintf(line.data(), line.size(), "%.3f ms a frame in mods, %d hooks a frame",
                              std::chrono::duration<double, std::milli>(spent).count() / every, calls / every);
                say(line.data());
                frames = 0;
                calls = 0;
                spent = {};
            }
        }

    private:
        static inline int depth = 0;
        static inline int frames = 0;
        static inline int calls = 0;
        static inline std::chrono::steady_clock::duration spent{};
        bool outermost;
        std::chrono::steady_clock::time_point begun;
    };

    // The menu and the list of players take the controllers before the game sees them.
    void take_menu_buttons() {
        // The session's settings, as the ROM reads them: while a bridge holds its lease.
        const bool leased = read_u32(link::mailbox_addr + link::mailbox_bridge_lease_offset) != 0;
        const uint32_t settings = link::mailbox_addr + link::mailbox_people_offset + link::people_settings_offset;
        overlay::game_settings({ static_cast<uint8_t>(leased ? read_u8(settings) : 0), static_cast<uint8_t>(leased ? read_u8(settings + 1) : 0) });
        // Digits only: what the mailbox holds came from the network through the bridge.
        std::string ping;
        const uint32_t ping_text = link::mailbox_addr + link::mailbox_people_offset + link::people_ping_offset;
        for (uint32_t at = 0; leased && at < link::ping_bytes; at++) {
            const auto digit = static_cast<char>(read_u8(ping_text + at));
            if (digit < '0' || digit > '9') {
                break;
            }
            ping += digit;
        }
        overlay::ping(std::move(ping));
        if (overlay::input(read_pad(), list_handlers())) {
            still_controllers();
        }
        take_list_button();
    }
