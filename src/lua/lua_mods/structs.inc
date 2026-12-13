// Structs in the console's memory, as Lua sees them.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- Structs in the console's memory, as Lua sees them ---

    struct CObject {
        uint32_t address;
        uint16_t type;  // a struct's index in types; an array's element type, where the element is a struct
        uint16_t count; // an array's length; 0 for a struct
        Kind element;   // an array's element
    };

    // What Lua's registry keeps for these. The metatable every struct and array has. The one userdata there is for
    // each of them while a mod holds it: as in sm64coopdx, a struct read twice is then one key of a mod's table, and
    // reading it again makes nothing new for the collector to clear. And each struct's fields by name, in tables of
    // Lua's own, which find a name by the string Lua already has for it.
    int cobject_meta = LUA_NOREF;
    int cobject_cache = LUA_NOREF;
    const void* cobject_meta_identity = nullptr;

    const TypeInfo* find_type(const char* name) {
        const auto* found = std::lower_bound(
            std::begin(data::types), std::end(data::types), name,
            [](const TypeInfo& type, const char* wanted) { return std::strcmp(type.name, wanted) < 0; });
        return found != std::end(data::types) && std::strcmp(found->name, name) == 0 ? found : nullptr;
    }

    uint16_t type_index(const char* name) {
        const TypeInfo* type = find_type(name);
        if (type == nullptr) {
            say(std::string{ "the generated tables have no struct " } + name);
            return 0;
        }
        return static_cast<uint16_t>(type - data::types);
    }

    const FieldInfo* find_field(const TypeInfo& type, const char* name) {
        const FieldInfo* end = type.fields + type.field_count;
        const FieldInfo* found = std::lower_bound(
            type.fields, end, name, [](const FieldInfo& field, const char* wanted) { return std::strcmp(field.name, wanted) < 0; });
        return found != end && std::strcmp(found->name, name) == 0 ? found : nullptr;
    }

    void push_cobject(lua_State* L, const CObject& wanted) {
        // What it is, as one number: its address, and above that its type, its element and its length.
        constexpr int type_shift = 32;
        constexpr int element_shift = 42;
        constexpr int count_shift = 46;
        static_assert(std::size(data::types) < (1U << (element_shift - type_shift)));
        const lua_Integer key = static_cast<lua_Integer>(wanted.address) | static_cast<lua_Integer>(wanted.type) << type_shift |
                                static_cast<lua_Integer>(wanted.element) << element_shift |
                                static_cast<lua_Integer>(wanted.count) << count_shift;
        lua_rawgeti(L, LUA_REGISTRYINDEX, cobject_cache);
        if (lua_rawgeti(L, -1, key) != LUA_TUSERDATA) {
            lua_pop(L, 1);
            *static_cast<CObject*>(lua_newuserdata(L, sizeof(CObject))) = wanted;
            lua_rawgeti(L, LUA_REGISTRYINDEX, cobject_meta);
            lua_setmetatable(L, -2);
            lua_pushvalue(L, -1);
            lua_rawseti(L, -3, key);
        }
        lua_remove(L, -2);
    }

    void push_struct(lua_State* L, uint16_t type, uint32_t address) {
        if (address == 0) {
            lua_pushnil(L);
            return;
        }
        push_cobject(L, { address, type, 0, Kind::Struct });
    }

    void push_array(lua_State* L, Kind element, uint16_t type, uint16_t count, uint32_t address) {
        push_cobject(L, { address, type, count, element });
    }

    // The struct or array a value is, or nullptr for anything else.
    CObject* to_cobject(lua_State* L, int index) {
        if (lua_type(L, index) != LUA_TUSERDATA || lua_getmetatable(L, index) == 0) {
            return nullptr;
        }
        const bool ours = lua_topointer(L, -1) == cobject_meta_identity;
        lua_pop(L, 1);
        return ours ? static_cast<CObject*>(lua_touserdata(L, index)) : nullptr;
    }

    void push_value(lua_State* L, Kind kind, uint16_t type, uint32_t address) {
        switch (kind) {
        case Kind::U8:
        case Kind::Bool: lua_pushinteger(L, read_u8(address)); break;
        case Kind::S8: lua_pushinteger(L, static_cast<int8_t>(read_u8(address))); break;
        case Kind::U16: lua_pushinteger(L, read_u16(address)); break;
        case Kind::S16: lua_pushinteger(L, static_cast<int16_t>(read_u16(address))); break;
        case Kind::U32: lua_pushinteger(L, read_u32(address)); break;
        case Kind::S32: lua_pushinteger(L, static_cast<int32_t>(read_u32(address))); break;
        case Kind::F32: lua_pushnumber(L, read_f32(address)); break;
        case Kind::Struct: push_struct(L, type, address); break;
        case Kind::Pointer: push_struct(L, type, read_u32(address)); break;
        case Kind::Opaque: lua_pushinteger(L, read_u32(address)); break;
        case Kind::String: lua_pushstring(L, read_string(read_u32(address)).c_str()); break;
        default: lua_pushnil(L); break; // 64-bit values: none of the game's fields that matter
        }
    }

    // An address a mod passes: a struct of the game's, nil, or a number that was read as one.
    uint32_t to_address(lua_State* L, int index) {
        if (const CObject* object = to_cobject(L, index)) {
            return object->address;
        }
        if (lua_isinteger(L, index) != 0) {
            return static_cast<uint32_t>(lua_tointeger(L, index));
        }
        return 0;
    }

    // sm64coopdx turns a number into the integer type it is stored as without complaint (a float into an s16).
    int64_t to_integer(lua_State* L, int index) {
        if (lua_isinteger(L, index) != 0) {
            return lua_tointeger(L, index);
        }
        if (lua_isboolean(L, index)) {
            return lua_toboolean(L, index);
        }
        const double number = lua_tonumber(L, index);
        return std::isfinite(number) ? static_cast<int64_t>(number) : 0;
    }

    bool store_value(lua_State* L, int index, Kind kind, uint32_t address) {
        switch (kind) {
        case Kind::U8:
        case Kind::S8:
        case Kind::Bool: write_u8(address, static_cast<uint8_t>(to_integer(L, index))); return true;
        case Kind::U16:
        case Kind::S16: write_u16(address, static_cast<uint16_t>(to_integer(L, index))); return true;
        case Kind::U32:
        case Kind::S32: write_u32(address, static_cast<uint32_t>(to_integer(L, index))); return true;
        case Kind::F32: write_f32(address, static_cast<float>(lua_tonumber(L, index))); return true;
        case Kind::Pointer:
        case Kind::Opaque: write_u32(address, to_address(L, index)); return true;
        default: return false;
        }
    }

    // The fields a mod gave objects with define_custom_obj_fields: kept here by the object's address, as the console's
    // Object has no room for them (sm64coopdx's has 0x40 slots more).
    constexpr const char* custom_fields_key = "b3313.custom_fields";
    constexpr const char* custom_values_key = "b3313.custom_values";

    bool push_custom_field(lua_State* L, uint32_t address, int key) {
        lua_getfield(L, LUA_REGISTRYINDEX, custom_fields_key);
        lua_pushvalue(L, key);
        const bool defined = lua_rawget(L, -2) != LUA_TNIL;
        lua_pop(L, 2);
        if (!defined) {
            return false;
        }
        lua_getfield(L, LUA_REGISTRYINDEX, custom_values_key);
        if (lua_rawgeti(L, -1, address) == LUA_TTABLE) {
            lua_pushvalue(L, key);
            lua_rawget(L, -2);
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_pushinteger(L, 0);
            }
            lua_replace(L, -3);
            lua_pop(L, 1);
        } else {
            lua_pop(L, 2);
            lua_pushinteger(L, 0);
        }
        return true;
    }

    bool store_custom_field(lua_State* L, uint32_t address, int key, int value) {
        lua_getfield(L, LUA_REGISTRYINDEX, custom_fields_key);
        lua_pushvalue(L, key);
        const bool defined = lua_rawget(L, -2) != LUA_TNIL;
        lua_pop(L, 2);
        if (!defined) {
            return false;
        }
        lua_getfield(L, LUA_REGISTRYINDEX, custom_values_key);
        if (lua_rawgeti(L, -1, address) != LUA_TTABLE) {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -1);
            lua_rawseti(L, -3, address);
        }
        lua_pushvalue(L, key);
        lua_pushvalue(L, value);
        lua_rawset(L, -3);
        lua_pop(L, 2);
        return true;
    }

    // An object the game has just made has none of the values the one before it at its address was given.
    void forget_custom_fields(lua_State* L, uint32_t address) {
        lua_getfield(L, LUA_REGISTRYINDEX, custom_values_key);
        lua_pushnil(L);
        lua_rawseti(L, -2, address);
        lua_pop(L, 1);
    }

    // A table of fields by name, as push_field_tables makes for each type.
    void push_fields(lua_State* L, const FieldInfo* fields, size_t count) {
        lua_createtable(L, 0, static_cast<int>(count));
        for (size_t i = 0; i < count; i++) {
            lua_pushlightuserdata(L, const_cast<FieldInfo*>(&fields[i]));
            lua_setfield(L, -2, fields[i].name);
        }
    }

    // A surface (a floor, a wall, a ceiling) is laid out as vanilla's in the 1.0.2 versions and another way in A2AE,
    // whose engine put first what its collision code reads. And sm64coopdx's mods read a surface's normal as a
    // vector (`m.floor.normal.y`), where the decompilation these tables come from has three floats. So a surface's
    // fields are written out here for both layouts, as sm64coopdx names them. Which layout the game has is told from
    // the first surface a mod reads: its normal is as long as 1 only where the game keeps it.
    constexpr uint32_t vanilla_normal = 0x1C;
    constexpr uint32_t a2ae_normal = 0x10;
    bool surface_layout_known = true; // nothing to tell until the mods are loaded

    const std::vector<FieldInfo>& surface_fields(bool is_a2ae) {
        const auto type_of = [](const char* name) {
            const TypeInfo* type = find_type(name);
            return static_cast<uint16_t>(type != nullptr ? type - data::types : 0);
        };
        static const uint16_t vec3f = type_of("Vec3f");
        static const uint16_t vec3s = type_of("Vec3s");
        static const uint16_t object = type_of("Object");
        static const std::vector<FieldInfo> vanilla{
            { "type", 0x00, Kind::S16, 0, 1 },         { "force", 0x02, Kind::S16, 0, 1 },
            { "flags", 0x04, Kind::S8, 0, 1 },         { "room", 0x05, Kind::S8, 0, 1 },
            { "lowerY", 0x06, Kind::S16, 0, 1 },       { "upperY", 0x08, Kind::S16, 0, 1 },
            { "vertex1", 0x0A, Kind::Struct, vec3s, 1 }, { "vertex2", 0x10, Kind::Struct, vec3s, 1 },
            { "vertex3", 0x16, Kind::Struct, vec3s, 1 }, { "normal", vanilla_normal, Kind::Struct, vec3f, 1 },
            { "originOffset", 0x28, Kind::F32, 0, 1 }, { "object", 0x2C, Kind::Pointer, object, 1 },
        };
        // A2AE keeps a surface's corners as three x, three y and three z, which sm64coopdx has no names for.
        static const std::vector<FieldInfo> a2ae{
            { "type", 0x00, Kind::S16, 0, 1 },         { "force", 0x02, Kind::S16, 0, 1 },
            { "flags", 0x04, Kind::S8, 0, 1 },         { "room", 0x05, Kind::S8, 0, 1 },
            { "object", 0x0C, Kind::Pointer, object, 1 }, { "normal", a2ae_normal, Kind::Struct, vec3f, 1 },
            { "originOffset", 0x1C, Kind::F32, 0, 1 }, { "lowerY", 0x2C, Kind::S16, 0, 1 },
            { "upperY", 0x2E, Kind::S16, 0, 1 },
        };
        return is_a2ae ? a2ae : vanilla;
    }

    // Whether the three floats there are a vector as long as 1, as a surface's normal is.
    bool is_unit_vector(uint32_t address) {
        constexpr float slack = 0.05F;
        const float x = read_f32(address);
        const float y = read_f32(address + 4);
        const float z = read_f32(address + 8);
        return std::abs(x * x + y * y + z * z - 1) < slack;
    }

    // Called from the metatable's functions, whose first upvalue the types' tables of fields are.
    void learn_surface_layout(lua_State* L, uint32_t surface) {
        const bool is_vanilla = is_unit_vector(surface + vanilla_normal);
        const bool is_a2ae = is_unit_vector(surface + a2ae_normal);
        if (is_vanilla == is_a2ae) {
            return; // this surface does not tell
        }
        surface_layout_known = true;
        if (is_a2ae) {
            const std::vector<FieldInfo>& fields = surface_fields(true);
            lua_pushvalue(L, lua_upvalueindex(1));
            push_fields(L, fields.data(), fields.size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(type_surface) + 1);
            lua_pop(L, 1);
        }
    }

    // Each struct's fields by name, for the metatable's functions to keep (their first upvalue): a table for each
    // type, by its number plus one. Two of an object's fields are also there by sm64coopdx's names for them, where
    // the decompilation these tables come from has others.
    void push_field_tables(lua_State* L) {
        static const std::pair<const char*, const char*> renamed[] = {
            { "oBehParams", "oBhvParams" },
            { "oBehParams2ndByte", "oBhvParams2ndByte" },
        };
        lua_createtable(L, static_cast<int>(std::size(data::types)), 0);
        for (size_t index = 0; index < std::size(data::types); index++) {
            const TypeInfo& type = data::types[index];
            if (std::strcmp(type.name, "Surface") == 0) {
                const std::vector<FieldInfo>& fields = surface_fields(false);
                push_fields(L, fields.data(), fields.size());
            } else {
                push_fields(L, type.fields, type.field_count);
            }
            if (std::strcmp(type.name, "Object") == 0) {
                for (const auto& [theirs, ours] : renamed) {
                    lua_getfield(L, -1, ours);
                    lua_setfield(L, -2, theirs);
                }
            }
            lua_rawseti(L, -2, static_cast<lua_Integer>(index) + 1);
        }
    }

    // The field of a struct that the key at that place of the stack names, or nullptr.
    const FieldInfo* field_named(lua_State* L, const CObject& object, int key) {
        lua_rawgeti(L, lua_upvalueindex(1), static_cast<lua_Integer>(object.type) + 1);
        lua_pushvalue(L, key);
        lua_rawget(L, -2);
        const auto* field = static_cast<const FieldInfo*>(lua_touserdata(L, -1));
        lua_pop(L, 2);
        return field;
    }

    // Lua calls these two for a struct or an array alone: the metatable is kept from mods (__metatable).
    int cobject_index(lua_State* L) {
        const auto* object = static_cast<const CObject*>(lua_touserdata(L, 1));
        if (object->count != 0) {
            // An array, counted from 1 as sm64coopdx's are.
            const lua_Integer at = lua_tointeger(L, 2);
            if (at < 1 || at > object->count) {
                lua_pushnil(L);
                return 1;
            }
            const uint32_t step = size_of(object->element, object->type);
            push_value(L, object->element, object->type, object->address + static_cast<uint32_t>(at - 1) * step);
            return 1;
        }
        if (object->type == type_surface && !surface_layout_known) {
            learn_surface_layout(L, object->address);
        }
        if (const FieldInfo* field = field_named(L, *object, 2)) {
            const uint32_t address = object->address + field->offset;
            if (field->count > 1) {
                push_array(L, field->kind, field->type, field->count, address);
            } else {
                push_value(L, field->kind, field->type, address);
            }
            return 1;
        }
        const char* key = lua_tostring(L, 2);
        if (key == nullptr) {
            lua_pushnil(L);
            return 1;
        }
        const TypeInfo& type = data::types[object->type];
        if (std::strcmp(key, "_pointer") == 0) {
            lua_pushinteger(L, object->address);
            return 1;
        }
        if (object->type == type_mario && std::strcmp(key, "playerIndex") == 0) {
            // sm64coopdx's own field: which of its players a Mario is. The game's two are 0 and 1; the other players'
            // are kept from spare_begin, at their index, and then those a mod does not see (mario_states_index).
            const bool spare = object->address >= spare_begin && object->address < spare_begin + 2 * max_players * type.size;
            lua_pushinteger(L, (object->address - (spare ? spare_begin : mario_states)) / type.size % max_players);
            return 1;
        }
        if (object->type == type_object && push_custom_field(L, object->address, 2)) {
            return 1;
        }
        complain(std::string{ type.name } + " has no field " + key + " here");
        lua_pushnil(L);
        return 1;
    }

    int cobject_newindex(lua_State* L) {
        const auto* object = static_cast<const CObject*>(lua_touserdata(L, 1));
        if (object->count != 0) {
            const lua_Integer at = lua_tointeger(L, 2);
            if (at >= 1 && at <= object->count) {
                const uint32_t step = size_of(object->element, object->type);
                store_value(L, 3, object->element, object->address + static_cast<uint32_t>(at - 1) * step);
            }
            return 0;
        }
        if (object->type == type_surface && !surface_layout_known) {
            learn_surface_layout(L, object->address);
        }
        if (const FieldInfo* field = field_named(L, *object, 2)) {
            if (field->count > 1 || !store_value(L, 3, field->kind, object->address + field->offset)) {
                complain(std::string{ data::types[object->type].name } + "." + field->name + " cannot be given a value whole: set its parts");
            }
            return 0;
        }
        const char* key = lua_tostring(L, 2);
        if (key == nullptr) {
            return 0;
        }
        const TypeInfo& type = data::types[object->type];
        if (object->type == type_object && store_custom_field(L, object->address, 2, 3)) {
            return 0;
        }
        complain(std::string{ type.name } + " has no field " + key + " to set here");
        return 0;
    }

    int cobject_eq(lua_State* L) {
        const CObject* a = to_cobject(L, 1);
        const CObject* b = to_cobject(L, 2);
        lua_pushboolean(L, a != nullptr && b != nullptr && a->address == b->address && a->count == b->count);
        return 1;
    }

    int cobject_len(lua_State* L) {
        lua_pushinteger(L, static_cast<const CObject*>(lua_touserdata(L, 1))->count);
        return 1;
    }

    int cobject_tostring(lua_State* L) {
        const auto* object = static_cast<const CObject*>(lua_touserdata(L, 1));
        lua_pushfstring(L, "%s: 0x%p", object->count != 0 ? "array" : data::types[object->type].name,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(object->address)));
        return 1;
    }
