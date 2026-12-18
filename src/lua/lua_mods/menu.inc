// The mod menu and chat commands (lua_overlay.h), and the globals sm64coopdx gives its players by.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- The mod menu and chat commands (lua_overlay.h) ---

    struct ChatCommand {
        std::string description;
        int callback;
    };
    std::map<std::string, ChatCommand> chat_commands;

    // hook_chat_command(command, description, function): the first mod to give a command has it, as in sm64coopdx.
    int l_hook_chat_command(lua_State* L) {
        if (lua_isstring(L, 1) == 0 || !lua_isfunction(L, 3)) {
            complain(place(L) + "hook_chat_command: it takes a command's name, what to say of it, and a function");
            return 0;
        }
        const std::string name = lua_tostring(L, 1);
        const std::string description = lua_isstring(L, 2) != 0 ? lua_tostring(L, 2) : "";
        if (chat_commands.contains(name)) {
            complain("the command /" + name + " was given by two mods: the first has it");
            return 0;
        }
        lua_pushvalue(L, 3);
        chat_commands[name] = { description, luaL_ref(L, LUA_REGISTRYINDEX) };
        overlay::add_command(name, description);
        net::add_chat_command(name, draw::unmarked(description));
        return 0;
    }

    // hook_mod_menu_text(text), _button(name, function), _checkbox(name, value, function),
    // _slider(name, value, least, most, function) and _inputbox(name, value, length, function). Each mod has its own
    // copies, which know the mod's name and which of the five they are. Each gives the element's number, which is
    // counted over all mods' elements as sm64coopdx counts it, and which the element's function is told.
    int l_hook_mod_menu(lua_State* L) {
        constexpr lua_Integer longest_input = 256;
        overlay::Element element;
        element.mod = lua_tostring(L, lua_upvalueindex(1));
        element.kind = static_cast<overlay::Kind>(lua_tointeger(L, lua_upvalueindex(2)));
        element.name = lua_tostring(L, 1) != nullptr ? lua_tostring(L, 1) : "";
        int function = 0;
        switch (element.kind) {
        case overlay::Kind::Button: function = 2; break;
        case overlay::Kind::Checkbox:
            element.checked = lua_toboolean(L, 2) != 0;
            function = 3;
            break;
        case overlay::Kind::Slider:
            element.value = lua_tonumber(L, 2);
            element.low = lua_tonumber(L, 3);
            element.high = lua_tonumber(L, 4);
            function = 5;
            break;
        case overlay::Kind::Inputbox:
            element.text = lua_isstring(L, 2) != 0 ? lua_tostring(L, 2) : "";
            element.most = static_cast<size_t>(std::clamp<lua_Integer>(to_integer(L, 3), 1, longest_input));
            function = 4;
            break;
        default: break;
        }
        element.callback = LUA_NOREF;
        if (function != 0 && lua_isfunction(L, function)) {
            lua_pushvalue(L, function);
            element.callback = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        lua_pushinteger(L, overlay::add(std::move(element)));
        return 1;
    }

    // update_mod_menu_element_name(index, name), _checkbox(index, value), _slider(index, value) and
    // _inputbox(index, value): the function's upvalue says which of the four it is. One for another kind of element
    // than the one at the index changes nothing, and nor does one that gives the value it has: a mod may give it at
    // every frame, which would otherwise have the open menu take everything anew at every frame.
    int l_update_mod_menu(lua_State* L) {
        enum What : lua_Integer { Name, Checkbox, Slider, Inputbox };
        overlay::Element* element = overlay::find(static_cast<int>(to_integer(L, 1)));
        if (element == nullptr) {
            return 0;
        }
        const lua_Integer what = lua_tointeger(L, lua_upvalueindex(1));
        const auto give = [](auto& field, auto value) {
            if (field != value) {
                field = std::move(value);
                overlay::touched();
            }
        };
        if (what == Name && lua_isstring(L, 2) != 0) {
            give(element->name, std::string{ lua_tostring(L, 2) });
        } else if (what == Checkbox && element->kind == overlay::Kind::Checkbox) {
            give(element->checked, lua_toboolean(L, 2) != 0);
        } else if (what == Slider && element->kind == overlay::Kind::Slider) {
            give(element->value, std::clamp(lua_tonumber(L, 2), element->low, element->high));
        } else if (what == Inputbox && element->kind == overlay::Kind::Inputbox && lua_isstring(L, 2) != 0) {
            give(element->text, std::string{ lua_tostring(L, 2) });
        }
        return 0;
    }

    // What the prelude calls a function of a mod's through (a sync table's hook): as any call of a mod's function,
    // with a fault reported and the caller going on.
    int l_call_reported(lua_State* L) {
        call(L, lua_gettop(L) - 1, 0, "a sync table's hook");
        return 0;
    }

    // mod_storage: a text file for each mod, a key and its value on a line.
    std::map<std::string, std::string> read_storage(const std::string& mod) {
        std::map<std::string, std::string> values;
        std::ifstream file{ storage_file(mod) };
        for (std::string line; std::getline(file, line);) {
            if (const size_t at = line.find('='); at != std::string::npos) {
                values[line.substr(0, at)] = line.substr(at + 1);
            }
        }
        return values;
    }

    std::string current_mod(lua_State* L) {
        lua_getfield(L, LUA_REGISTRYINDEX, "b3313.current_mod");
        std::string name = lua_isstring(L, -1) != 0 ? lua_tostring(L, -1) : "mod";
        lua_pop(L, 1);
        return name;
    }

    // A function's mod is the one whose file is running or whose environment it was made in: the storage's name is
    // kept as an upvalue of each mod's own copies of these functions.
    std::string storage_mod(lua_State* L) {
        return lua_isstring(L, lua_upvalueindex(1)) != 0 ? lua_tostring(L, lua_upvalueindex(1)) : current_mod(L);
    }

    int l_storage_save(lua_State* L) {
        const std::string mod = storage_mod(L);
        std::string key = luaL_checkstring(L, 1);
        std::string value = luaL_tolstring(L, 2, nullptr);
        if (key.find_first_of("=\r\n") != std::string::npos || value.find_first_of("\r\n") != std::string::npos) {
            lua_pushboolean(L, 0);
            return 1;
        }
        std::map<std::string, std::string> values = read_storage(mod);
        values[key] = value;
        std::error_code error;
        const std::filesystem::path kept = storage_file(mod);
        std::filesystem::create_directories(kept.parent_path(), error);
        std::ofstream file{ kept, std::ios::trunc };
        for (const auto& [name, text] : values) {
            file << name << '=' << text << '\n';
        }
        lua_pushboolean(L, file.good());
        return 1;
    }

    int l_storage_load(lua_State* L) {
        const std::map<std::string, std::string> values = read_storage(storage_mod(L));
        const auto found = values.find(luaL_checkstring(L, 1));
        if (found == values.end()) {
            lua_pushnil(L);
        } else {
            lua_pushstring(L, found->second.c_str());
        }
        return 1;
    }

    int l_storage_load_number(lua_State* L) {
        const std::map<std::string, std::string> values = read_storage(storage_mod(L));
        const auto found = values.find(luaL_checkstring(L, 1));
        lua_pushnumber(L, found == values.end() ? 0 : std::strtod(found->second.c_str(), nullptr));
        return 1;
    }

    int l_storage_load_bool(lua_State* L) {
        const std::map<std::string, std::string> values = read_storage(storage_mod(L));
        const auto found = values.find(luaL_checkstring(L, 1));
        lua_pushboolean(L, found != values.end() && found->second == "true");
        return 1;
    }

    int l_storage_exists(lua_State* L) {
        lua_pushboolean(L, read_storage(storage_mod(L)).contains(luaL_checkstring(L, 1)));
        return 1;
    }

    // --- The globals sm64coopdx gives its players by ---

    // gMarioStates[i]: the game's Mario for 0, and for the others a Mario of zeros, who is in no level, but for what
    // mirror_players writes of another player who is here.
    int mario_states_index(lua_State* L) {
        const lua_Integer at = lua_tointeger(L, 2);
        if (lua_isinteger(L, 2) == 0 || at < 0 || at >= max_players) {
            lua_pushnil(L);
            return 1;
        }
        const uint32_t size = data::types[type_mario].size;
        push_struct(L, type_mario, at == 0 ? mario_states : mod_sees(L, at) ? spare_begin + static_cast<uint32_t>(at) * size : hidden_mario(at));
        return 1;
    }

    int controllers_index(lua_State* L) {
        const lua_Integer at = lua_tointeger(L, 2);
        if (lua_isinteger(L, 2) == 0 || at < 0 || at >= max_players) {
            lua_pushnil(L);
            return 1;
        }
        const uint32_t size = data::types[type_controller].size;
        // Past the game's three, a controller of zeros, in the spare stretch after the Marios.
        push_struct(L, type_controller, at < 3 ? controllers + static_cast<uint32_t>(at) * size : spare_begin + 0x8000 + static_cast<uint32_t>(at) * size);
        return 1;
    }

    // gNetworkPlayers[i]: this game's player, and in an Extended Multiplayer session the others; where they are is
    // read as it is asked.
    int network_player_index(lua_State* L) {
        lua_getfield(L, 1, "localIndex");
        const lua_Integer index = lua_tointeger(L, -1);
        lua_pop(L, 1);
        const char* key = lua_tostring(L, 2);
        if (key == nullptr) {
            lua_pushnil(L);
        } else if (std::strcmp(key, "connected") == 0) {
            lua_pushboolean(L, mod_sees(L, index));
        } else if (!mod_sees(L, index)) {
            // A player the mod does not see is as one not there: nowhere, no name.
            if (std::strcmp(key, "name") == 0) {
                lua_pushliteral(L, "");
            } else if (std::strcmp(key, "currAreaSyncValid") == 0 || std::strcmp(key, "currLevelSyncValid") == 0) {
                lua_pushboolean(L, 0);
            } else {
                lua_pushinteger(L, 0);
            }
        } else if (std::strcmp(key, "currLevelNum") == 0) {
            const uint32_t slot = player_slot(index);
            lua_pushinteger(L, static_cast<int16_t>(index == 0 ? read_u16(curr_level) : slot != 0 ? read_u16(slot + link::player_slot_level_num_offset) : 0));
        } else if (std::strcmp(key, "currAreaIndex") == 0) {
            const uint32_t slot = player_slot(index);
            lua_pushinteger(L, index == 0 ? static_cast<int16_t>(read_u16(curr_area_index)) : slot != 0 ? read_u8(slot + link::player_slot_area_index_offset) : 0);
        } else if (std::strcmp(key, "currAreaSyncValid") == 0 || std::strcmp(key, "currLevelSyncValid") == 0) {
            lua_pushboolean(L, player_is_here(index));
        } else if (std::strcmp(key, "name") == 0) {
            lua_pushstring(L, player_name(index).c_str());
        } else {
            // What this game has none of (acts, courses by number, palettes, models) is 0.
            lua_pushinteger(L, 0);
        }
        return 1;
    }
