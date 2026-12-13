// Behaviors and objects, and the rest of sm64coopdx's API.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- Behaviors and objects ---

    // The game's object lists and the fields of an object this program reads itself, by the generated tables' offsets.
    constexpr uint32_t object_lists = 0x803610E8;   // gObjectLists: the lists' array, an ObjectNode each
    constexpr uint32_t segment_table = 0x8033B400;  // sSegmentTable
    constexpr uint32_t loaded_models = 0x8032DDC4;  // gLoadedGraphNodes: the level's models, by number
    constexpr uint32_t node_next = 0x60;            // ObjectNode.next
    constexpr uint32_t node_size = 0x68;
    constexpr int object_list_count = 13;
    constexpr uint32_t lua_marker = 0x4C756121;     // "Lua!" in an object's unused1: its Lua init has run
    constexpr int first_custom_behavior = 0x10000;  // sm64coopdx's own numbers end far below

    struct ObjectOffsets {
        uint32_t behavior, command, stack_index, active, unused1, pos_x, pos_y, pos_z, shared_child;
    };
    ObjectOffsets object_offsets{};

    uint32_t offset_of(const char* type, const char* field) {
        const TypeInfo* info = find_type(type);
        const FieldInfo* found = info != nullptr ? find_field(*info, field) : nullptr;
        if (found == nullptr) {
            say(std::string{ "the generated tables have no " } + type + "." + field);
            return 0;
        }
        return found->offset;
    }

    // A behavior a mod gave Lua functions: one of the game's, watched or replaced, or a new one. Those that run Lua
    // alone have a behavior script of their own in the spare stretch, which calls back here.
    struct LuaBehavior {
        int id;
        uint32_t original; // the game's script, by its segmented address, as the segments are not yet loaded when a
                           // mod is; 0 for a new behavior
        uint32_t script;   // its own script; 0 for one watched beside the game's
        int init;          // registry references, or LUA_NOREF
        int loop;
    };
    std::vector<LuaBehavior> lua_behaviors;

    constexpr uint32_t scripts_begin = spare_begin + 0xC000;
    constexpr uint32_t script_size = 0x20;
    constexpr uint32_t init_shim = spare_begin + 0xF000; // addresses the natives below are called by
    constexpr uint32_t loop_shim = spare_begin + 0xF008;

    uint32_t to_virtual(uint32_t address) {
        if (address >= 0x80000000U) {
            return address;
        }
        return (read_u32(segment_table + 4 * (address >> 24)) + (address & 0x00FFFFFFU)) | 0x80000000U;
    }

    // The behavior script a number stands for, as the game's spawn functions take it; 0 if the game has none.
    uint32_t behavior_script(lua_Integer id) {
        for (const LuaBehavior& behavior : lua_behaviors) {
            if (behavior.id == id && behavior.script != 0) {
                return behavior.script;
            }
        }
        for (const a2ae_lua::CompatBehavior& behavior : data::compat_behaviors) {
            if (behavior.id == id) {
                return behavior.address;
            }
        }
        return 0;
    }

    // sm64coopdx's number for the behavior an object runs, or -1.
    lua_Integer behavior_id(uint32_t script) {
        for (const LuaBehavior& behavior : lua_behaviors) {
            if (behavior.script == script) {
                return behavior.id;
            }
        }
        for (const a2ae_lua::CompatBehavior& behavior : data::compat_behaviors) {
            if (behavior.address != 0 && to_virtual(behavior.address) == script) {
                return behavior.id;
            }
        }
        return -1;
    }

    bool runs_behavior(uint32_t object, lua_Integer id) {
        const uint32_t script = behavior_script(id);
        return script != 0 && read_u32(object + object_offsets.behavior) == to_virtual(script);
    }

    // Every object in the game's lists that is in use, in the lists' order.
    template <typename Visit> void each_object(int only_list, Visit visit) {
        const uint32_t lists = read_u32(object_lists);
        for (int list = 0; lists != 0 && list < object_list_count; list++) {
            if (only_list >= 0 && list != only_list) {
                continue;
            }
            const uint32_t head = lists + static_cast<uint32_t>(list) * node_size;
            int guard = 0;
            for (uint32_t object = read_u32(head + node_next); object != head && object != 0 && guard < 512;
                 object = read_u32(object + node_next), guard++) {
                if (read_u16(object + object_offsets.active) != 0 && !visit(object)) {
                    return;
                }
            }
        }
    }

    // A behavior's number as a mod gives it: one that is nil (a behavior the mod's DynOS files would have defined,
    // which are not read here) is no behavior, and no object runs it.
    lua_Integer behavior_argument(lua_State* L, int index) {
        return lua_isinteger(L, index) != 0 ? lua_tointeger(L, index) : -1;
    }

    int l_obj_get_first(lua_State* L) {
        uint32_t found = 0;
        each_object(static_cast<int>(luaL_checkinteger(L, 1)), [&](uint32_t object) {
            found = object;
            return false;
        });
        push_struct(L, type_object, found);
        return 1;
    }

    // The object after one in its own list, with a behavior if one is asked for.
    uint32_t next_object(uint32_t object, lua_Integer id) {
        const uint32_t lists = read_u32(object_lists);
        int guard = 0;
        for (uint32_t next = read_u32(object + node_next); next != 0 && guard < 512; next = read_u32(next + node_next), guard++) {
            if (next >= lists && next < lists + object_list_count * node_size) {
                return 0; // back at the list's head
            }
            if (read_u16(next + object_offsets.active) != 0 && (id < 0 || runs_behavior(next, id))) {
                return next;
            }
        }
        return 0;
    }

    int l_obj_get_next(lua_State* L) {
        push_struct(L, type_object, next_object(to_address(L, 1), -1));
        return 1;
    }

    int l_obj_get_first_with_behavior_id(lua_State* L) {
        const lua_Integer id = behavior_argument(L, 1);
        uint32_t found = 0;
        each_object(-1, [&](uint32_t object) {
            if (runs_behavior(object, id)) {
                found = object;
                return false;
            }
            return true;
        });
        push_struct(L, type_object, found);
        return 1;
    }

    int l_obj_get_next_with_same_behavior_id(lua_State* L) {
        const uint32_t object = to_address(L, 1);
        const lua_Integer id = behavior_id(read_u32(object + object_offsets.behavior));
        push_struct(L, type_object, id < 0 ? 0 : next_object(object, id));
        return 1;
    }

    int l_obj_has_behavior_id(lua_State* L) {
        const uint32_t object = to_address(L, 1);
        lua_pushinteger(L, object != 0 && runs_behavior(object, behavior_argument(L, 2)) ? 1 : 0);
        return 1;
    }

    int l_obj_count_objects_with_behavior_id(lua_State* L) {
        const lua_Integer id = behavior_argument(L, 1);
        lua_Integer count = 0;
        each_object(-1, [&](uint32_t object) {
            count += runs_behavior(object, id) ? 1 : 0;
            return true;
        });
        lua_pushinteger(L, count);
        return 1;
    }

    int l_obj_get_nearest_object_with_behavior_id(lua_State* L) {
        const uint32_t from = to_address(L, 1);
        const lua_Integer id = behavior_argument(L, 2);
        uint32_t nearest = 0;
        double best = 1e30;
        each_object(-1, [&](uint32_t object) {
            if (object != from && runs_behavior(object, id)) {
                const double dx = read_f32(object + object_offsets.pos_x) - read_f32(from + object_offsets.pos_x);
                const double dy = read_f32(object + object_offsets.pos_y) - read_f32(from + object_offsets.pos_y);
                const double dz = read_f32(object + object_offsets.pos_z) - read_f32(from + object_offsets.pos_z);
                if (const double distance = dx * dx + dy * dy + dz * dz; distance < best) {
                    best = distance;
                    nearest = object;
                }
            }
            return true;
        });
        push_struct(L, type_object, nearest);
        return 1;
    }

    int l_get_id_from_behavior(lua_State* L) {
        lua_pushinteger(L, behavior_id(to_virtual(to_address(L, 1))));
        return 1;
    }

    int l_get_behavior_from_id(lua_State* L) {
        lua_pushinteger(L, behavior_script(luaL_checkinteger(L, 1)));
        return 1;
    }

    // The game's number for one of sm64coopdx's models; a model the game has none of is no model.
    uint32_t game_model(lua_Integer id) {
        for (const a2ae_lua::CompatModel& model : data::compat_models) {
            if (model.id == id) {
                return model.game < 0 ? 0 : static_cast<uint32_t>(model.game);
            }
        }
        return 0;
    }

    int l_obj_set_model_extended(lua_State* L) {
        const uint32_t object = to_address(L, 1);
        const uint32_t models = read_u32(loaded_models);
        if (object != 0 && models != 0) {
            write_u32(object + object_offsets.shared_child, read_u32(models + 4 * game_model(luaL_checkinteger(L, 2))));
        }
        return 0;
    }

    // spawn_non_sync_object(behavior, model, x, y, z, setup): by the game's spawn_object_at_origin, with Mario's object
    // for the parent as sm64coopdx has it; then the mod's setup function is given the object.
    int l_spawn_object(lua_State* L) {
        static const int32_t spawn = a2ae_live::function_address("spawn_object_at_origin");
        const uint32_t script = behavior_script(behavior_argument(L, 1));
        const uint32_t parent = read_u32(mario_object);
        if (spawn == 0 || script == 0 || parent == 0 || game_ctx == nullptr) {
            lua_pushnil(L);
            return 1;
        }
        uint32_t object = 0;
        {
            GameCall call;
            call.integer(parent);
            call.integer(0);
            call.integer(game_model(behavior_argument(L, 2)));
            call.integer(script);
            call.run(spawn);
            object = call.result_integer;
        }
        if (object == 0) {
            lua_pushnil(L);
            return 1;
        }
        write_f32(object + object_offsets.pos_x, static_cast<float>(lua_tonumber(L, 3)));
        write_f32(object + object_offsets.pos_y, static_cast<float>(lua_tonumber(L, 4)));
        write_f32(object + object_offsets.pos_z, static_cast<float>(lua_tonumber(L, 5)));
        if (lua_isfunction(L, 6)) {
            lua_pushvalue(L, 6);
            push_struct(L, type_object, object);
            call(L, 1, 0, "spawn's setup function");
        }
        push_struct(L, type_object, object);
        return 1;
    }

    // hook_behavior(id or nil, object list, replace, init, loop): Lua functions for one of the game's behaviors, beside
    // it or in its place, or for a new one. Returns the behavior's number.
    int l_hook_behavior(lua_State* L) {
        const bool is_new = lua_isnil(L, 1);
        const lua_Integer list = luaL_optinteger(L, 2, 0);
        const bool replaces = is_new || lua_toboolean(L, 3) != 0;
        LuaBehavior behavior{};
        behavior.id = is_new ? first_custom_behavior + static_cast<int>(lua_behaviors.size())
                             : static_cast<int>(luaL_checkinteger(L, 1));
        if (!is_new) {
            const uint32_t script = behavior_script(behavior.id);
            if (script == 0) {
                complain("hook_behavior: the game has no behavior numbered " + std::to_string(behavior.id));
                lua_pushinteger(L, behavior.id);
                return 1;
            }
            behavior.original = script;
        }
        const auto reference = [L](int index) {
            if (!lua_isfunction(L, index)) {
                return LUA_NOREF;
            }
            lua_pushvalue(L, index);
            return luaL_ref(L, LUA_REGISTRYINDEX);
        };
        behavior.init = reference(4);
        behavior.loop = reference(5);
        if (replaces) {
            const size_t scripts = static_cast<size_t>(
                std::count_if(lua_behaviors.begin(), lua_behaviors.end(), [](const LuaBehavior& b) { return b.script != 0; }));
            if (scripts_begin + (scripts + 1) * script_size > init_shim) {
                return luaL_error(L, "hook_behavior: no room for another behavior");
            }
            behavior.script = scripts_begin + static_cast<uint32_t>(scripts) * script_size;
            // BEGIN(list); CALL_NATIVE(init); BEGIN_LOOP; CALL_NATIVE(loop); END_LOOP
            const uint32_t words[] = { static_cast<uint32_t>(list & 0xFF) << 16, 0x0C000000, init_shim, 0x08000000, 0x0C000000, loop_shim, 0x09000000, 0 };
            for (uint32_t i = 0; i < std::size(words); i++) {
                write_u32(behavior.script + 4 * i, words[i]);
            }
        }
        lua_behaviors.push_back(behavior);
        lua_pushinteger(L, behavior.id);
        return 1;
    }

    void call_behavior(int function, uint32_t object) {
        if (function == LUA_NOREF || state == nullptr) {
            return;
        }
        lua_rawgeti(state, LUA_REGISTRYINDEX, function);
        push_struct(state, type_object, object);
        call(state, 1, 0, "a behavior");
    }

    // The natives a Lua behavior's script calls: for the object the game is updating.
    void behavior_shim(uint8_t* rdram, recomp_context* ctx, bool is_init) {
        game_rdram = rdram;
        recomp_context* const outer = game_ctx;
        game_ctx = ctx;
        const uint32_t object = read_u32(current_object);
        const uint32_t script = read_u32(object + object_offsets.behavior);
        for (const LuaBehavior& behavior : lua_behaviors) {
            if (behavior.script == script) {
                call_behavior(is_init ? behavior.init : behavior.loop, object);
                break;
            }
        }
        game_ctx = outer;
    }

    void init_shim_native(uint8_t* rdram, recomp_context* ctx) {
        behavior_shim(rdram, ctx, true);
    }

    void loop_shim_native(uint8_t* rdram, recomp_context* ctx) {
        behavior_shim(rdram, ctx, false);
    }

    // As the game is about to update an object: one whose behavior a mod replaced is given the mod's script.
    void before_object_update() {
        const uint32_t object = read_u32(current_object);
        const uint32_t script = read_u32(object + object_offsets.behavior);
        for (const LuaBehavior& behavior : lua_behaviors) {
            if (behavior.original != 0 && behavior.script != 0 && to_virtual(behavior.original) == script) {
                write_u32(object + object_offsets.behavior, behavior.script);
                write_u32(object + object_offsets.command, behavior.script);
                write_u32(object + object_offsets.stack_index, 0);
                return;
            }
        }
    }

    // As the game has updated an object: a mod's functions beside the game's behavior, the init once for each object.
    void after_object_update() {
        const uint32_t object = read_u32(current_object);
        const uint32_t script = read_u32(object + object_offsets.behavior);
        // By index: a callback may hook another behavior.
        for (size_t i = 0; i < lua_behaviors.size(); i++) {
            const LuaBehavior behavior = lua_behaviors[i];
            if (behavior.original != 0 && behavior.script == 0 && to_virtual(behavior.original) == script) {
                if (read_u32(object + object_offsets.unused1) != lua_marker) {
                    write_u32(object + object_offsets.unused1, lua_marker);
                    call_behavior(behavior.init, object);
                }
                call_behavior(behavior.loop, object);
            }
        }
    }

    // --- The rest of sm64coopdx's API ---

    // A function of the API that this program has not written: it does nothing and returns nothing of the kind the
    // real one returns, and says so once.
    int l_unwritten(lua_State* L) {
        complain(std::string{ lua_tostring(L, lua_upvalueindex(1)) } + " does nothing here yet");
        note_missing(L, lua_tostring(L, lua_upvalueindex(1)));
        switch (lua_tointeger(L, lua_upvalueindex(2))) {
        case 'n': lua_pushinteger(L, 0); return 1;
        case 'b': lua_pushboolean(L, 0); return 1;
        case 's': lua_pushstring(L, ""); return 1;
        default: return 0;
        }
    }

    int l_storage_remove(lua_State* L) {
        const std::string mod = storage_mod(L);
        std::map<std::string, std::string> values = read_storage(mod);
        const bool removed = values.erase(luaL_checkstring(L, 1)) != 0;
        std::ofstream file{ storage_file(mod), std::ios::trunc };
        for (const auto& [name, text] : values) {
            file << name << '=' << text << '\n';
        }
        lua_pushboolean(L, removed);
        return 1;
    }

    int l_storage_clear(lua_State* L) {
        std::error_code error;
        lua_pushboolean(L, std::filesystem::remove(storage_file(storage_mod(L)), error));
        return 1;
    }

    // get_date_and_time(): the PC's clock, as C's struct tm has it (the month from 0, the year from 1900).
    int l_get_date_and_time(lua_State* L) {
        const time_t now = time(nullptr);
        tm local{};
        localtime_s(&local, &now);
        lua_newtable(L);
        const std::pair<const char*, int> parts[] = {
            { "year", local.tm_year }, { "month", local.tm_mon },   { "day", local.tm_mday },
            { "hour", local.tm_hour }, { "minute", local.tm_min },  { "second", local.tm_sec },
        };
        for (const auto& [name, value] : parts) {
            lua_pushinteger(L, value);
            lua_setfield(L, -2, name);
        }
        return 1;
    }

    // hud_get_value and hud_set_value: sm64coopdx's HUD_DISPLAY_LIVES (0), _COINS, _STARS, _WEDGES, _KEYS, _FLAGS and
    // _TIMER (6) are the game's HudDisplay's s16 fields, in that order.
    constexpr lua_Integer hud_values = 7;

    int l_hud_get_value(lua_State* L) {
        const lua_Integer which = luaL_checkinteger(L, 1);
        lua_pushinteger(L, which >= 0 && which < hud_values ? static_cast<int16_t>(read_u16(hud_display + 2 * static_cast<uint32_t>(which))) : 0);
        return 1;
    }

    int l_hud_set_value(lua_State* L) {
        const lua_Integer which = luaL_checkinteger(L, 1);
        if (which >= 0 && which < hud_values) {
            write_u16(hud_display + 2 * static_cast<uint32_t>(which), static_cast<uint16_t>(to_integer(L, 2)));
        }
        return 0;
    }

    // warp_to_level(level, area, act): by the game's initiate_warp to the node a level is entered by, and the play mode
    // that carries a warp out. True if the game was told.
    constexpr uint32_t entry_node = 0x0A;
    constexpr int16_t play_mode_change_area = 3;
    constexpr int16_t play_mode_change_level = 4;
    constexpr uint8_t warp_type_change_level = 1;

    bool warp_to(lua_Integer level, lua_Integer area, uint32_t node) {
        static const int32_t initiate_warp = a2ae_live::function_address("initiate_warp");
        if (initiate_warp == 0 || game_ctx == nullptr || level <= 0) {
            return false;
        }
        {
            GameCall call;
            call.integer(static_cast<uint32_t>(level));
            call.integer(static_cast<uint32_t>(area));
            call.integer(node);
            call.integer(0);
            call.run(initiate_warp);
        }
        write_u16(play_mode, static_cast<uint16_t>(read_u8(warp_dest) == warp_type_change_level ? play_mode_change_level
                                                                                            : play_mode_change_area));
        return true;
    }

    int l_warp_to_level(lua_State* L) {
        lua_pushboolean(L, warp_to(luaL_checkinteger(L, 1), luaL_optinteger(L, 2, 1), entry_node));
        return 1;
    }

    int l_warp_to_warpnode(lua_State* L) {
        lua_pushboolean(L, warp_to(luaL_checkinteger(L, 1), luaL_optinteger(L, 2, 1), static_cast<uint32_t>(luaL_optinteger(L, 4, entry_node))));
        return 1;
    }

    int l_warp_restart_level(lua_State* L) {
        lua_pushboolean(L, warp_to(static_cast<int16_t>(read_u16(curr_level)), static_cast<int16_t>(read_u16(curr_area_index)), entry_node));
        return 1;
    }

    int l_warp_to_start_level(lua_State* L) {
        constexpr lua_Integer castle_grounds = 16;
        lua_pushboolean(L, warp_to(castle_grounds, 1, entry_node));
        return 1;
    }

    int l_get_language(lua_State* L) {
        lua_pushstring(L, "English");
        return 1;
    }
