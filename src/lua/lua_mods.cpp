// Lua mods (lua_api.h): the Lua state, the mods loaded into it, sm64coopdx's hooks called from the game's functions,
// its structs read and written in the console's memory, and the game's functions called from Lua.

#include "lua_api.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include "librecomp/overlays.hpp"
#include "sm64.h"

extern "C" recomp_func_t* get_function(int32_t addr);

namespace a2ae_lua::data {
    using a2ae_lua::CompatBehavior;
    using a2ae_lua::CompatFunction;
    using a2ae_lua::CompatModel;
// NOLINTBEGIN: generated (tools/gen_lua_api.py)
#include "generated/api_data.inc"
#include "generated/compat_data.inc"
    // NOLINTEND
} // namespace a2ae_lua::data

namespace {
    using a2ae_lua::ArgInfo;
    using a2ae_lua::CompatFunction;
    using a2ae_lua::FieldInfo;
    using a2ae_lua::FunctionInfo;
    using a2ae_lua::Kind;
    using a2ae_lua::TypeInfo;
    namespace data = a2ae_lua::data;

    // sm64coopdx's events, by its names. A mod may register for any of them; the ones this program calls are those
    // run_game_hook and run_frame name (docs/LUA.md lists them).
#define B3313_LUA_EVENTS(X)                                                                                            \
    X(UPDATE) X(MARIO_UPDATE) X(BEFORE_MARIO_UPDATE) X(ON_SET_MARIO_ACTION) X(BEFORE_PHYS_STEP)                        \
    X(ALLOW_PVP_ATTACK) X(ON_PVP_ATTACK) X(ON_PLAYER_CONNECTED) X(ON_PLAYER_DISCONNECTED) X(ON_HUD_RENDER)             \
    X(ALLOW_INTERACT) X(ON_INTERACT) X(ON_LEVEL_INIT) X(ON_WARP) X(ON_SYNC_VALID) X(ON_OBJECT_UNLOAD)                  \
    X(ON_SYNC_OBJECT_UNLOAD) X(ON_PAUSE_EXIT) X(GET_STAR_COLLECTION_DIALOG) X(ON_SET_CAMERA_MODE)                      \
    X(ON_OBJECT_RENDER) X(ON_DEATH) X(ON_PACKET_RECEIVE) X(USE_ACT_SELECT) X(ON_CHANGE_CAMERA_ANGLE)                   \
    X(ON_SCREEN_TRANSITION) X(ALLOW_HAZARD_SURFACE) X(ON_CHAT_MESSAGE) X(OBJECT_SET_MODEL) X(CHARACTER_SOUND)          \
    X(BEFORE_SET_MARIO_ACTION) X(JOINED_GAME) X(ON_OBJECT_ANIM_UPDATE) X(ON_DIALOG) X(ON_EXIT) X(DIALOG_SOUND)         \
    X(ON_HUD_RENDER_BEHIND) X(ON_COLLIDE_LEVEL_BOUNDS) X(MIRROR_MARIO_RENDER)                                          \
    X(MARIO_OVERRIDE_PHYS_STEP_DEFACTO_SPEED) X(ON_OBJECT_LOAD) X(ON_PLAY_SOUND) X(ON_SEQ_LOAD) X(ON_ATTACK_OBJECT)    \
    X(ON_LANGUAGE_CHANGED) X(ON_MODS_LOADED) X(ON_NAMETAGS_RENDER) X(ON_DJUI_THEME_CHANGED) X(ON_GEO_PROCESS)          \
    X(BEFORE_GEO_PROCESS) X(ON_GEO_PROCESS_CHILDREN) X(MARIO_OVERRIDE_GEOMETRY_INPUTS) X(ON_INTERACTIONS)              \
    X(ALLOW_FORCE_WATER_ACTION) X(BEFORE_WARP) X(ON_INSTANT_WARP) X(MARIO_OVERRIDE_FLOOR_CLASS) X(ON_ADD_SURFACE)      \
    X(ON_CLEAR_AREAS) X(ON_PACKET_BYTESTRING_RECEIVE) X(ON_FIND_WALL_COLLISION) X(ON_FIND_FLOOR) X(ON_FIND_CEIL)       \
    X(ON_FIND_WATER_LEVEL) X(ON_FIND_POISON_GAS_LEVEL) X(ON_FIND_SURFACE_ON_RAY) X(ON_DYNOS_PACK_TOGGLED)              \
    X(BEFORE_PLAY_MODE_UPDATE) X(ON_PLAY_MODE_UPDATE)

    enum Event : int {
#define X(name) name,
        B3313_LUA_EVENTS(X)
#undef X
            EVENT_COUNT,
    };

    constexpr const char* event_names[] = {
#define X(name) "HOOK_" #name,
        B3313_LUA_EVENTS(X)
#undef X
    };

    // The game functions hooked, in the order of the numbers run_game_hook is given.
    enum GameHookId : size_t {
        GameLoopBegin,
        MarioUpdateBegin,
        MarioUpdateEnd,
        SetActionBegin,
        SetActionEnd,
        LevelInitEnd,
        AfterWarpEnd,
        HudRenderEnd,
        InteractionsEnd,
        TriggerWarpBegin,
        ObjectUpdateBegin,
        ObjectUpdateEnd,
        GroundStepBegin,
        AirStepBegin,
        WaterStepBegin,
        HangStepBegin,
        PlaySoundBegin,
        ActionGroupFirst, // seven: one for each of the game's groups of actions
        InteractFirst = ActionGroupFirst + 7, // and one entry and one return for each of interact_functions after it
    };

    // The game's interaction handlers: each is (MarioState*, u32 interactType, Object*) and returns whether it acted.
    constexpr const char* interact_functions[] = {
        "interact_coin",       "interact_water_ring", "interact_star_or_key", "interact_bbh_entrance",
        "interact_warp",       "interact_warp_door",  "interact_door",        "interact_cannon_base",
        "interact_igloo_barrier", "interact_tornado", "interact_whirlpool",   "interact_strong_wind",
        "interact_flame",      "interact_snufit_bullet", "interact_clam_or_bubba", "interact_bully",
        "interact_shock",      "interact_mr_blizzard", "interact_hit_from_below", "interact_bounce_top",
        "interact_unknown_08", "interact_damage",     "interact_breakable",   "interact_koopa_shell",
        "interact_pole",       "interact_hoot",       "interact_cap",         "interact_grabbable",
        "interact_text",
    };

    std::vector<a2ae_lua::GameHook> hook_list() {
        std::vector<a2ae_lua::GameHook> hooks{
            { "thread5_game_loop", false },          { "bhv_mario_update", false }, { "bhv_mario_update", true },
            { "set_mario_action", false },           { "set_mario_action", true },  { "init_level", true },
            { "init_mario_after_warp", true },       { "render_hud", true },        { "mario_process_interactions", true },
            { "level_trigger_warp", false },
            { "cur_obj_update", false },             { "cur_obj_update", true },
            { "perform_ground_step", false },        { "perform_air_step", false },
            { "perform_water_step", false },         { "perform_hanging_step", false },
            { "play_sound", false },
            { "mario_execute_stationary_action", false }, { "mario_execute_moving_action", false },
            { "mario_execute_airborne_action", false },   { "mario_execute_submerged_action", false },
            { "mario_execute_cutscene_action", false },   { "mario_execute_automatic_action", false },
            { "mario_execute_object_action", false },
        };
        for (const char* name : interact_functions) {
            hooks.push_back({ name, false });
            hooks.push_back({ name, true });
        }
        return hooks;
    }

    // The game's variables, by their addresses, the same in all three versions (syms/sm64.us.datasyms.toml).
    constexpr uint32_t mario_states = 0x8033B170;    // gMarioStates[2]
    constexpr uint32_t controllers = 0x8033AF90;     // gControllers[3]
    constexpr uint32_t lakitu_state = 0x8033C698;    // gLakituState
    constexpr uint32_t hud_display = 0x8033B260;     // gHudDisplay
    constexpr uint32_t global_timer = 0x8032D5D4;    // gGlobalTimer, u32
    constexpr uint32_t curr_level = 0x8032DDF8;      // gCurrLevelNum, s16
    constexpr uint32_t curr_area_index = 0x8033BACA; // gCurrAreaIndex, s16
    constexpr uint32_t curr_save_file = 0x8032DDF4;  // gCurrSaveFileNum, s16
    constexpr uint32_t play_mode = 0x8033B238;       // sCurrPlayMode, s16
    constexpr uint32_t warp_dest = 0x8033B248;       // sWarpDest: type, levelNum, areaIdx, nodeId (u8 each), arg (u32)
    constexpr uint32_t mario_object = 0x80361158;    // gMarioObject
    constexpr uint32_t current_object = 0x80361160;  // gCurrentObject
    constexpr int16_t play_mode_paused = 2;
    constexpr uint32_t warp_op_death = 0x12;
    constexpr uint32_t warp_op_warp_floor = 0x13;

    // The console's RAM, and past it a stretch this program keeps for Lua: zeroed MarioStates for the players sm64coopdx
    // has and this game does not, so that a mod reading gMarioStates[1] to [15] reads a Mario who is nowhere.
    constexpr uint32_t ram_begin = 0x80000400;
    constexpr uint32_t ram_end = 0x80800000;
    constexpr uint32_t spare_begin = 0x80A00000;
    constexpr uint32_t spare_end = 0x80A10000;
    constexpr int max_players = 16;

    lua_State* state = nullptr;
    uint8_t* game_rdram = nullptr;
    recomp_context* game_ctx = nullptr;
    bool mods_loaded = false;
    std::array<std::vector<int>, EVENT_COUNT> callbacks; // registry references, by event
    uint16_t type_mario = 0;
    uint16_t type_object = 0;
    uint16_t type_controller = 0;
    uint16_t type_lakitu = 0;
    uint16_t type_hud = 0;
    uint16_t type_vec3f = 0;
    uint32_t mario_action_offset = 0;
    std::filesystem::path storage_folder;

    // --- The console's memory ---

    bool readable(uint32_t address, uint32_t size) {
        return (address >= ram_begin && address + size <= ram_end) ||
               (address >= spare_begin && address + size <= spare_end);
    }

    gpr reg(uint32_t address) {
        return static_cast<gpr>(static_cast<int32_t>(address));
    }

    uint32_t read_u32(uint32_t address) {
        uint8_t* rdram = game_rdram;
        return readable(address, 4) ? static_cast<uint32_t>(MEM_W(0, reg(address))) : 0;
    }

    uint16_t read_u16(uint32_t address) {
        uint8_t* rdram = game_rdram;
        return readable(address, 2) ? static_cast<uint16_t>(MEM_HU(0, reg(address))) : 0;
    }

    uint8_t read_u8(uint32_t address) {
        uint8_t* rdram = game_rdram;
        return readable(address, 1) ? static_cast<uint8_t>(MEM_BU(0, reg(address))) : 0;
    }

    void write_u32(uint32_t address, uint32_t value) {
        uint8_t* rdram = game_rdram;
        if (readable(address, 4)) {
            MEM_W(0, reg(address)) = static_cast<int32_t>(value);
        }
    }

    void write_u16(uint32_t address, uint16_t value) {
        uint8_t* rdram = game_rdram;
        if (readable(address, 2)) {
            MEM_H(0, reg(address)) = static_cast<int16_t>(value);
        }
    }

    void write_u8(uint32_t address, uint8_t value) {
        uint8_t* rdram = game_rdram;
        if (readable(address, 1)) {
            MEM_B(0, reg(address)) = static_cast<int8_t>(value);
        }
    }

    float read_f32(uint32_t address) {
        const uint32_t bits = read_u32(address);
        float value = 0;
        std::memcpy(&value, &bits, sizeof value);
        return value;
    }

    void write_f32(uint32_t address, float value) {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof bits);
        write_u32(address, bits);
    }

    std::string read_string(uint32_t address) {
        std::string text;
        for (uint32_t at = address; readable(at, 1) && text.size() < 1024; at++) {
            const char c = static_cast<char>(read_u8(at));
            if (c == 0) {
                break;
            }
            text.push_back(c);
        }
        return text;
    }

    uint32_t size_of(Kind kind, uint16_t type) {
        switch (kind) {
        case Kind::U8:
        case Kind::S8:
        case Kind::Bool: return 1;
        case Kind::U16:
        case Kind::S16: return 2;
        case Kind::U64:
        case Kind::S64:
        case Kind::F64: return 8;
        case Kind::Struct: return data::types[type].size;
        default: return 4;
        }
    }

    // --- Messages ---

    void say(const std::string& line) {
        printf("lua: %s\n", line.c_str());
        fflush(stdout);
    }

    // A fault is said once for each place it comes from, as a hook runs every frame.
    void complain(const std::string& what) {
        static std::map<std::string, int> said;
        if (++said[what] == 1) {
            say(what);
        }
    }

    // --- Structs in the console's memory, as Lua sees them ---

    constexpr const char* cobject_name = "b3313.cobject";

    struct CObject {
        uint32_t address;
        uint16_t type;  // a struct's index in types; an array's element type, where the element is a struct
        uint16_t count; // an array's length; 0 for a struct
        Kind element;   // an array's element
    };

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

    void push_struct(lua_State* L, uint16_t type, uint32_t address) {
        if (address == 0) {
            lua_pushnil(L);
            return;
        }
        auto* object = static_cast<CObject*>(lua_newuserdata(L, sizeof(CObject)));
        *object = { address, type, 0, Kind::Struct };
        luaL_setmetatable(L, cobject_name);
    }

    void push_array(lua_State* L, Kind element, uint16_t type, uint16_t count, uint32_t address) {
        auto* object = static_cast<CObject*>(lua_newuserdata(L, sizeof(CObject)));
        *object = { address, type, count, element };
        luaL_setmetatable(L, cobject_name);
    }

    CObject* to_cobject(lua_State* L, int index) {
        return static_cast<CObject*>(luaL_testudata(L, index, cobject_name));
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

    // A field by the name the decompilation these tables come from has for it, where sm64coopdx's is another.
    const char* decomp_name(const char* name) {
        static const std::pair<const char*, const char*> renamed[] = {
            { "oBehParams", "oBhvParams" },
            { "oBehParams2ndByte", "oBhvParams2ndByte" },
        };
        for (const auto& [theirs, ours] : renamed) {
            if (std::strcmp(name, theirs) == 0) {
                return ours;
            }
        }
        return name;
    }

    int cobject_index(lua_State* L) {
        const CObject* object = to_cobject(L, 1);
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
        const char* key = lua_tostring(L, 2);
        if (key == nullptr) {
            lua_pushnil(L);
            return 1;
        }
        const TypeInfo& type = data::types[object->type];
        key = decomp_name(key);
        if (const FieldInfo* field = find_field(type, key)) {
            const uint32_t address = object->address + field->offset;
            if (field->count > 1) {
                push_array(L, field->kind, field->type, field->count, address);
            } else {
                push_value(L, field->kind, field->type, address);
            }
            return 1;
        }
        if (std::strcmp(key, "_pointer") == 0) {
            lua_pushinteger(L, object->address);
            return 1;
        }
        if (object->type == type_mario && std::strcmp(key, "playerIndex") == 0) {
            // sm64coopdx's own field: which of its players a Mario is. The game's two are 0 and 1.
            lua_pushinteger(L, (object->address - mario_states) / type.size % max_players);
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
        const CObject* object = to_cobject(L, 1);
        if (object->count != 0) {
            const lua_Integer at = lua_tointeger(L, 2);
            if (at >= 1 && at <= object->count) {
                const uint32_t step = size_of(object->element, object->type);
                store_value(L, 3, object->element, object->address + static_cast<uint32_t>(at - 1) * step);
            }
            return 0;
        }
        const char* key = lua_tostring(L, 2);
        if (key == nullptr) {
            return 0;
        }
        const TypeInfo& type = data::types[object->type];
        key = decomp_name(key);
        if (const FieldInfo* field = find_field(type, key)) {
            if (field->count > 1 || !store_value(L, 3, field->kind, object->address + field->offset)) {
                complain(std::string{ type.name } + "." + key + " cannot be given a value whole: set its parts");
            }
            return 0;
        }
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
        lua_pushinteger(L, to_cobject(L, 1)->count);
        return 1;
    }

    int cobject_tostring(lua_State* L) {
        const CObject* object = to_cobject(L, 1);
        lua_pushfstring(L, "%s: 0x%p", object->count != 0 ? "array" : data::types[object->type].name,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(object->address)));
        return 1;
    }

    // --- Calling the game ---

    // A call of a game function from this program: the registers as they were are put back when it is over, as the game
    // code around the hook goes on with them, and what the call needs in memory (strings, vectors given as Lua tables,
    // arguments past the fourth) is put below the game's stack pointer.
    class GameCall {
    public:
        GameCall() : saved(*game_ctx), free_below(static_cast<uint32_t>(game_ctx->r29) - 0x10) {}
        GameCall(const GameCall&) = delete;
        GameCall& operator=(const GameCall&) = delete;
        ~GameCall() {
            *game_ctx = saved;
        }

        // Room in the console's memory for the length of the call.
        uint32_t allocate(uint32_t size) {
            free_below = (free_below - size) & ~7U;
            return free_below;
        }

        uint32_t string(const char* text) {
            const size_t length = std::strlen(text);
            const uint32_t at = allocate(static_cast<uint32_t>(length) + 1);
            for (size_t i = 0; i <= length; i++) {
                write_u8(at + static_cast<uint32_t>(i), static_cast<uint8_t>(text[i]));
            }
            return at;
        }

        void integer(uint32_t value) {
            slots.push_back({ value, false });
        }

        void number(float value) {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof bits);
            slots.push_back({ bits, true });
        }

        // The console's calling convention: the first four words in $a0 to $a3 and the rest on the stack, but floats
        // that come first, at most two, in $f12 and $f14.
        void run(int32_t function) {
            constexpr size_t in_registers = 4;
            constexpr uint32_t frame = 0x40;
            recomp_context& ctx = *game_ctx;
            const uint32_t sp = (free_below - frame - 4 * static_cast<uint32_t>(slots.size())) & ~7U;
            gpr* const registers[in_registers] = { &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7 };
            bool floats_lead = true;
            for (size_t i = 0; i < slots.size(); i++) {
                floats_lead = floats_lead && slots[i].is_float;
                if (floats_lead && i < 2) {
                    (i == 0 ? ctx.f12 : ctx.f14).u32l = slots[i].bits;
                } else if (i < in_registers) {
                    *registers[i] = reg(slots[i].bits);
                } else {
                    write_u32(sp + 4 * static_cast<uint32_t>(i), slots[i].bits);
                }
            }
            ctx.r29 = reg(sp);
            get_function(function)(game_rdram, &ctx);
            result_integer = static_cast<uint32_t>(ctx.r2);
            result_float = ctx.f0.fl;
        }

        uint32_t result_integer = 0;
        float result_float = 0;

    private:
        struct Slot {
            uint32_t bits;
            bool is_float;
        };
        recomp_context saved;
        uint32_t free_below;
        std::vector<Slot> slots;
    };

    // A vector given as a Lua table, put in memory for a call and read back after it, as sm64coopdx does: the game's
    // functions write their results into the vectors they are given.
    struct VectorArgument {
        int index;
        uint32_t address;
        Kind element;
    };

    Kind vector_element(const TypeInfo& type) {
        return type.field_count > 0 ? type.fields[0].kind : Kind::F32;
    }

    bool is_vector(const TypeInfo& type) {
        return std::strncmp(type.name, "Vec3", 4) == 0;
    }

    void vector_to_memory(lua_State* L, const VectorArgument& vector) {
        static const char* const parts[] = { "x", "y", "z" };
        const uint32_t step = size_of(vector.element, 0);
        for (uint32_t i = 0; i < 3; i++) {
            lua_getfield(L, vector.index, parts[i]);
            store_value(L, -1, vector.element, vector.address + i * step);
            lua_pop(L, 1);
        }
    }

    void vector_from_memory(lua_State* L, const VectorArgument& vector) {
        static const char* const parts[] = { "x", "y", "z" };
        const uint32_t step = size_of(vector.element, 0);
        for (uint32_t i = 0; i < 3; i++) {
            push_value(L, vector.element, 0, vector.address + i * step);
            lua_setfield(L, vector.index, parts[i]);
        }
    }

    // A game function called from Lua: its description and its address are the closure's.
    int call_game_function(lua_State* L) {
        const auto* function = static_cast<const FunctionInfo*>(lua_touserdata(L, lua_upvalueindex(1)));
        const auto address = static_cast<int32_t>(lua_tointeger(L, lua_upvalueindex(2)));
        if (game_ctx == nullptr) {
            return luaL_error(L, "%s was called while the game is not running", function->name);
        }
        GameCall call;
        std::vector<VectorArgument> vectors;
        for (int i = 0; i < function->arg_count; i++) {
            const ArgInfo& arg = function->args[i];
            const int index = i + 1;
            switch (arg.kind) {
            case Kind::F32: call.number(static_cast<float>(lua_tonumber(L, index))); break;
            case Kind::Pointer:
                if (lua_istable(L, index) && is_vector(data::types[arg.type])) {
                    const VectorArgument vector{ index, call.allocate(data::types[arg.type].size),
                                                 vector_element(data::types[arg.type]) };
                    vector_to_memory(L, vector);
                    vectors.push_back(vector);
                    call.integer(vector.address);
                } else {
                    call.integer(to_address(L, index));
                }
                break;
            case Kind::Opaque: call.integer(to_address(L, index)); break;
            case Kind::String: call.integer(lua_isstring(L, index) != 0 ? call.string(lua_tostring(L, index)) : 0); break;
            default: call.integer(static_cast<uint32_t>(to_integer(L, index))); break;
            }
        }
        call.run(address);
        for (const VectorArgument& vector : vectors) {
            vector_from_memory(L, vector);
        }
        switch (function->ret.kind) {
        case Kind::Void: return 0;
        case Kind::F32: lua_pushnumber(L, call.result_float); return 1;
        case Kind::U8:
        case Kind::Bool: lua_pushinteger(L, static_cast<uint8_t>(call.result_integer)); return 1;
        case Kind::S8: lua_pushinteger(L, static_cast<int8_t>(call.result_integer)); return 1;
        case Kind::U16: lua_pushinteger(L, static_cast<uint16_t>(call.result_integer)); return 1;
        case Kind::S16: lua_pushinteger(L, static_cast<int16_t>(call.result_integer)); return 1;
        case Kind::S32: lua_pushinteger(L, static_cast<int32_t>(call.result_integer)); return 1;
        case Kind::Pointer: push_struct(L, function->ret.type, call.result_integer); return 1;
        case Kind::String: lua_pushstring(L, read_string(call.result_integer).c_str()); return 1;
        default: lua_pushinteger(L, call.result_integer); return 1;
        }
    }

    bool callable(const FunctionInfo& function) {
        const auto wide = [](Kind kind) { return kind == Kind::U64 || kind == Kind::S64 || kind == Kind::F64 || kind == Kind::Struct; };
        return !wide(function.ret.kind) &&
               std::none_of(function.args, function.args + function.arg_count, [&](const ArgInfo& arg) { return wide(arg.kind); });
    }

    int l_unwritten(lua_State* L);

    // One of sm64coopdx's own names: a behavior's or a model's number, a constant of its enums, or a function of
    // its API that nothing here carries out.
    bool push_compat_name(lua_State* L, const char* name) {
        const auto by_name = [](const auto& entry, const char* wanted) { return std::strcmp(entry.name, wanted) < 0; };
        const auto find = [&](const auto& table) {
            const auto* found = std::lower_bound(std::begin(table), std::end(table), name, by_name);
            return found != std::end(table) && std::strcmp(found->name, name) == 0 ? found : nullptr;
        };
        if (const auto* behavior = find(data::compat_behaviors)) {
            lua_pushinteger(L, behavior->id);
        } else if (const auto* model = find(data::compat_models)) {
            lua_pushinteger(L, model->id);
        } else if (const auto* constant = find(data::compat_constants)) {
            lua_pushinteger(L, constant->value);
        } else if (const CompatFunction* function = find(data::compat_functions)) {
            lua_pushstring(L, name);
            lua_pushinteger(L, function->returns);
            lua_pushcclosure(L, l_unwritten, 2);
        } else {
            return false;
        }
        return true;
    }

    // A name a mod uses that Lua does not know: a game function or a constant of the generated tables, kept in the
    // globals once found.
    int global_index(lua_State* L) {
        const char* name = lua_tostring(L, 2);
        if (name == nullptr) {
            lua_pushnil(L);
            return 1;
        }
        const auto by_name = [](const auto& entry, const char* wanted) { return std::strcmp(entry.name, wanted) < 0; };
        const auto* constant = std::lower_bound(std::begin(data::int_constants), std::end(data::int_constants), name, by_name);
        if (constant != std::end(data::int_constants) && std::strcmp(constant->name, name) == 0) {
            lua_pushinteger(L, constant->value);
        } else if (const auto* number = std::lower_bound(std::begin(data::float_constants), std::end(data::float_constants), name, by_name);
                   number != std::end(data::float_constants) && std::strcmp(number->name, name) == 0) {
            lua_pushnumber(L, number->value);
        } else if (const auto* function = std::lower_bound(std::begin(data::functions), std::end(data::functions), name, by_name);
                   function != std::end(data::functions) && std::strcmp(function->name, name) == 0 && callable(*function)) {
            const int32_t address = a2ae_live::function_address(name);
            if (address == 0) {
                // The game has the function in the decompilation and B3313 rewrote it, so its name is lost.
                lua_pushnil(L);
                return 1;
            }
            lua_pushlightuserdata(L, const_cast<FunctionInfo*>(function));
            lua_pushinteger(L, address);
            lua_pushcclosure(L, call_game_function, 2);
        } else if (!push_compat_name(L, name)) {
            lua_pushnil(L);
            return 1;
        }
        lua_pushvalue(L, 2);
        lua_pushvalue(L, -2);
        lua_rawset(L, 1);
        return 1;
    }

    bool call(lua_State* L, int arguments, int results, const std::string& what);
    std::string storage_mod(lua_State* L);
    std::map<std::string, std::string> read_storage(const std::string& mod);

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
        std::ofstream file{ storage_folder / (mod + ".sav"), std::ios::trunc };
        for (const auto& [name, text] : values) {
            file << name << '=' << text << '\n';
        }
        lua_pushboolean(L, removed);
        return 1;
    }

    int l_storage_clear(lua_State* L) {
        std::error_code error;
        lua_pushboolean(L, std::filesystem::remove(storage_folder / (storage_mod(L) + ".sav"), error));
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

    // --- Stopping the game's function, and Mario's actions in Lua ---

    // Set by a hook at a function's entry to have the function skipped: the generated code returns when it is set as
    // the hook comes back (live_recomp.cpp gives the generator its address, and clears it before every hook).
    uint8_t skip_flag = 0;

    // Has the hooked function return `value` without running.
    void skip_function_with(recomp_context* ctx, uint32_t value) {
        ctx->r2 = reg(value);
        skip_flag = 1;
    }

    // hook_mario_action's functions, by the action: called in place of the game's own code for the action's group.
    std::map<uint32_t, int> action_hooks;
    uint32_t allocated_actions = 0;
    // How often the game has run one of its groups' functions for Mario this frame. It does so again whenever an
    // action gives way to another, a few times at most; a mod that refuses the change the action asks for every
    // time would have it go round for good, so past this many the frame's actions are ended.
    int action_rounds = 0;
    constexpr int action_rounds_most = 64;
    constexpr uint32_t custom_action_flag = 0x40000000; // sm64coopdx's ACT_FLAG_CUSTOM_ACTION
    constexpr uint32_t custom_action_index_bits = 0x3F;

    // allocate_mario_action(flags): a new action's number, the flags with an index of its own in the low bits.
    int l_allocate_mario_action(lua_State* L) {
        const auto flags = static_cast<uint32_t>(to_integer(L, 1));
        lua_pushinteger(L, (flags & ~custom_action_index_bits) | custom_action_flag | (allocated_actions++ & custom_action_index_bits));
        return 1;
    }

    // hook_mario_action(action, function or { every_frame = function, gravity = function }): the gravity function is
    // not called yet.
    int l_hook_mario_action(lua_State* L) {
        const auto action = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        if (lua_istable(L, 2)) {
            if (lua_getfield(L, 2, "every_frame") != LUA_TFUNCTION) {
                lua_pop(L, 1);
                lua_rawgeti(L, 2, 0); // ACTION_HOOK_EVERY_FRAME
            }
            lua_getfield(L, 2, "gravity");
            if (!lua_isnil(L, -1)) {
                complain("hook_mario_action's gravity function is not called here yet");
            }
            lua_pop(L, 1);
        } else {
            lua_pushvalue(L, 2);
        }
        if (!lua_isfunction(L, -1)) {
            return luaL_error(L, "hook_mario_action: no function for action 0x%08x", action);
        }
        action_hooks[action] = luaL_ref(L, LUA_REGISTRYINDEX);
        return 0;
    }

    // --- sm64coopdx's own functions ---

    int l_hook_event(lua_State* L) {
        const lua_Integer event = luaL_checkinteger(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        if (event < 0 || event >= EVENT_COUNT) {
            return luaL_error(L, "hook_event: no event %d", static_cast<int>(event));
        }
        lua_pushvalue(L, 2);
        callbacks.at(static_cast<size_t>(event)).push_back(luaL_ref(L, LUA_REGISTRYINDEX));
        return 0;
    }

    // Registered and not yet called by anything: said once, so that a mod's writer knows.
    int l_not_yet(lua_State* L) {
        complain(std::string{ lua_tostring(L, lua_upvalueindex(1)) } + " does nothing here yet");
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

    int l_one(lua_State* L) {
        lua_pushinteger(L, 1);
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
        lua_pushinteger(L, m != nullptr && m->address == mario_states ? 1 : 0);
        return 1;
    }

    int l_local_mario(lua_State* L) {
        push_struct(L, type_mario, mario_states);
        return 1;
    }

    // The screen as the game draws it: sm64coopdx's RESOLUTION_N64.
    int l_screen_width(lua_State* L) {
        lua_pushnumber(L, 320);
        return 1;
    }

    int l_screen_height(lua_State* L) {
        lua_pushnumber(L, 240);
        return 1;
    }

    int l_nothing(lua_State* /*L*/) {
        return 0;
    }

    // The colour a mod set for its drawing, kept for djui_hud_get_color.
    std::array<lua_Integer, 4> hud_color{ 255, 255, 255, 255 };

    int l_set_color(lua_State* L) {
        for (size_t i = 0; i < hud_color.size(); i++) {
            hud_color.at(i) = std::clamp<lua_Integer>(to_integer(L, static_cast<int>(i) + 1), 0, 255);
        }
        return 0;
    }

    int l_get_color(lua_State* L) {
        static const char* const parts[] = { "r", "g", "b", "a" };
        lua_newtable(L);
        for (size_t i = 0; i < hud_color.size(); i++) {
            lua_pushinteger(L, hud_color.at(i));
            lua_setfield(L, -2, parts[i]);
        }
        return 1;
    }

    // The game's own text, which it draws with the HUD: capitals and digits, 16 pixels high, 12 a letter.
    constexpr int hud_letter_width = 12;
    constexpr int hud_letter_height = 16;

    int l_measure_text(lua_State* L) {
        size_t length = 0;
        luaL_checklstring(L, 1, &length);
        lua_pushnumber(L, static_cast<lua_Number>(length) * hud_letter_width);
        return 1;
    }

    // djui_hud_print_text(text, x, y, scale): by the game's print_text, whose place is the text's lower left corner
    // with y counted up from the bottom, where sm64coopdx's is its upper left with y counted down.
    int l_print_text(lua_State* L) {
        static const int32_t print_text = a2ae_live::function_address("print_text");
        if (print_text == 0 || game_ctx == nullptr) {
            return 0;
        }
        std::string text = luaL_checkstring(L, 1);
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        GameCall call;
        call.integer(static_cast<uint32_t>(static_cast<int32_t>(lua_tonumber(L, 2))));
        call.integer(static_cast<uint32_t>(240 - hud_letter_height - static_cast<int32_t>(lua_tonumber(L, 3))));
        call.integer(call.string(text.c_str()));
        call.run(print_text);
        return 0;
    }

    // mod_storage: a text file for each mod, a key and its value on a line.
    std::map<std::string, std::string> read_storage(const std::string& mod) {
        std::map<std::string, std::string> values;
        std::ifstream file{ storage_folder / (mod + ".sav") };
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
        std::filesystem::create_directories(storage_folder, error);
        std::ofstream file{ storage_folder / (mod + ".sav"), std::ios::trunc };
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

    // gMarioStates[i]: the game's Mario for 0, and for the others a Mario of zeros, who is in no level.
    int mario_states_index(lua_State* L) {
        const lua_Integer at = lua_tointeger(L, 2);
        if (lua_isinteger(L, 2) == 0 || at < 0 || at >= max_players) {
            lua_pushnil(L);
            return 1;
        }
        const uint32_t size = data::types[type_mario].size;
        push_struct(L, type_mario, at == 0 ? mario_states : spare_begin + static_cast<uint32_t>(at) * size);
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

    // gNetworkPlayers[i]: this game's player is the one connected, and where they are is read as it is asked.
    int network_player_index(lua_State* L) {
        lua_getfield(L, 1, "localIndex");
        const lua_Integer index = lua_tointeger(L, -1);
        lua_pop(L, 1);
        const char* key = lua_tostring(L, 2);
        if (key == nullptr) {
            lua_pushnil(L);
        } else if (std::strcmp(key, "connected") == 0) {
            lua_pushboolean(L, index == 0);
        } else if (std::strcmp(key, "currLevelNum") == 0) {
            lua_pushinteger(L, index == 0 ? static_cast<int16_t>(read_u16(curr_level)) : 0);
        } else if (std::strcmp(key, "currAreaIndex") == 0) {
            lua_pushinteger(L, index == 0 ? static_cast<int16_t>(read_u16(curr_area_index)) : 0);
        } else if (std::strcmp(key, "currAreaSyncValid") == 0 || std::strcmp(key, "currLevelSyncValid") == 0) {
            lua_pushboolean(L, index == 0);
        } else if (std::strcmp(key, "name") == 0) {
            lua_pushstring(L, index == 0 ? "Mario" : "");
        } else {
            // What this game has none of (acts, courses by number, palettes, models) is 0.
            lua_pushinteger(L, 0);
        }
        return 1;
    }

    void make_globals(lua_State* L) {
        const auto indexed = [L](const char* name, lua_CFunction index) {
            lua_newtable(L);
            lua_newtable(L);
            lua_pushcfunction(L, index);
            lua_setfield(L, -2, "__index");
            lua_setmetatable(L, -2);
            lua_setglobal(L, name);
        };
        indexed("gMarioStates", mario_states_index);
        indexed("gControllers", controllers_index);

        lua_newtable(L); // gNetworkPlayers
        lua_newtable(L); // gPlayerSyncTable
        for (int i = 0; i < max_players; i++) {
            lua_newtable(L);
            lua_pushinteger(L, i);
            lua_setfield(L, -2, "localIndex");
            lua_pushinteger(L, i);
            lua_setfield(L, -2, "globalIndex");
            lua_newtable(L);
            lua_pushcfunction(L, network_player_index);
            lua_setfield(L, -2, "__index");
            lua_setmetatable(L, -2);
            lua_rawseti(L, -3, i);
            lua_newtable(L);
            lua_rawseti(L, -2, i);
        }
        lua_setglobal(L, "gPlayerSyncTable");
        lua_setglobal(L, "gNetworkPlayers");

        // Kept by each game for itself: nothing here is sent to another player yet.
        for (const char* name : { "gGlobalSyncTable", "gLevelValues", "gBehaviorValues", "gServerSettings", "gNametagsSettings" }) {
            lua_newtable(L);
            lua_setglobal(L, name);
        }
        push_struct(L, type_lakitu, lakitu_state);
        lua_setglobal(L, "gLakituState");
        push_struct(L, type_hud, hud_display);
        lua_setglobal(L, "gHudDisplay");
        lua_pushinteger(L, max_players);
        lua_setglobal(L, "MAX_PLAYERS");
        for (int i = 0; i < EVENT_COUNT; i++) {
            lua_pushinteger(L, i);
            lua_setglobal(L, event_names[i]);
        }
        lua_pushinteger(L, EVENT_COUNT);
        lua_setglobal(L, "HOOK_MAX");
    }

    // What sm64coopdx adds to Lua's own libraries in Lua, and the names it has for the fonts and resolutions its
    // drawing takes, which here choose nothing.
    constexpr const char* prelude = R"lua(
math.randomseed(get_time())
function math.clamp(a, lo, hi) if a < lo then return lo elseif a > hi then return hi end return a end
function math.lerp(a, b, t) return a + (b - a) * t end
function math.invlerp(a, b, x) return (x - a) / (b - a) end
function math.remap(a, b, c, d, x) return c + (d - c) * ((x - a) / (b - a)) end
function math.round(x) return x > 0 and math.floor(x + 0.5) or math.ceil(x - 0.5) end
function math.sign(x) return x > 0 and 1 or (x < 0 and -1 or 0) end
function math.sign0(x) return x >= 0 and 1 or -1 end
function math.sqr(x) return x * x end
function math.hypot(a, b) return math.sqrt(a * a + b * b) end
local function wrap(bits, signed)
    local span = 1 << bits
    return function(x)
        x = math.floor(x) & (span - 1)
        if signed and x >= span // 2 then x = x - span end
        return x
    end
end
math.s8, math.s16, math.s32 = wrap(8, true), wrap(16, true), wrap(32, true)
math.u8, math.u16, math.u32 = wrap(8, false), wrap(16, false), wrap(32, false)
function table.copy(t) local c = {} for k, v in pairs(t) do c[k] = v end return c end
function table.deepcopy(t)
    if type(t) ~= 'table' then return t end
    local c = {} for k, v in pairs(t) do c[k] = table.deepcopy(v) end return c
end
function create_read_only_table(t)
    return setmetatable({}, { __index = t, __newindex = function() error('attempt to update a read-only table', 2) end })
end
gTextures = setmetatable({}, { __index = function(_, name) return { name = name, width = 16, height = 16 } end })
gVec3fZero = { x = 0, y = 0, z = 0 }
gVec3fOne = { x = 1, y = 1, z = 1 }
gVec3sZero = { x = 0, y = 0, z = 0 }
gGlobalSoundSource = { x = 0, y = 0, z = 0 }
RESOLUTION_DJUI, RESOLUTION_N64 = 0, 1
FONT_NORMAL, FONT_MENU, FONT_HUD, FONT_ALIASED, FONT_CUSTOM_HUD, FONT_RECOLOR_HUD, FONT_SPECIAL, FONT_TINY = 0, 1, 2, 3, 4, 5, 6, 7
ACTION_HOOK_EVERY_FRAME, ACTION_HOOK_GRAVITY = 0, 1
ACT_FLAG_CUSTOM_ACTION = 0x40000000
)lua";

    void register_functions(lua_State* L) {
        static const luaL_Reg functions[] = {
            { "hook_event", l_hook_event },
            { "define_custom_obj_fields", l_define_custom_obj_fields },
            { "djui_chat_message_create", l_chat_message },
            { "djui_popup_create", l_chat_message },
            { "log_to_console", l_log },
            { "print", l_print },
            { "network_is_server", l_true },
            { "network_is_moderator", l_true },
            { "network_local_index_from_global", l_same_index },
            { "network_global_index_from_local", l_same_index },
            { "network_player_connected_count", l_one },
            { "is_game_paused", l_is_game_paused },
            { "get_global_timer", l_get_global_timer },
            { "get_time", l_get_time },
            { "get_current_save_file_num", l_get_current_save_file_num },
            { "sins", l_sins },
            { "coss", l_coss },
            { "is_player_active", l_is_player_active },
            { "nearest_mario_state_to_object", l_local_mario },
            { "nearest_player_to_object", l_local_mario },
            { "djui_hud_get_screen_width", l_screen_width },
            { "djui_hud_get_screen_height", l_screen_height },
            { "djui_hud_measure_text", l_measure_text },
            { "djui_hud_print_text", l_print_text },
            { "djui_hud_set_resolution", l_nothing },
            { "djui_hud_set_font", l_nothing },
            { "djui_hud_set_color", l_set_color },
            { "djui_hud_get_color", l_get_color },
            { "djui_hud_set_rotation", l_nothing },
            { "djui_hud_reset_color", l_nothing },
            { "mod_storage_save", l_storage_save },
            { "mod_storage_save_number", l_storage_save },
            { "mod_storage_save_bool", l_storage_save },
            { "mod_storage_load", l_storage_load },
            { "mod_storage_load_number", l_storage_load_number },
            { "mod_storage_load_bool", l_storage_load_bool },
            { "mod_storage_exists", l_storage_exists },
            { "mod_storage_remove", l_storage_remove },
            { "mod_storage_clear", l_storage_clear },
            { "hook_behavior", l_hook_behavior },
            { "hook_mario_action", l_hook_mario_action },
            { "allocate_mario_action", l_allocate_mario_action },
            { "obj_get_first", l_obj_get_first },
            { "obj_get_next", l_obj_get_next },
            { "obj_get_first_with_behavior_id", l_obj_get_first_with_behavior_id },
            { "obj_get_next_with_same_behavior_id", l_obj_get_next_with_same_behavior_id },
            { "obj_has_behavior_id", l_obj_has_behavior_id },
            { "obj_count_objects_with_behavior_id", l_obj_count_objects_with_behavior_id },
            { "obj_get_nearest_object_with_behavior_id", l_obj_get_nearest_object_with_behavior_id },
            { "get_id_from_behavior", l_get_id_from_behavior },
            { "get_behavior_from_id", l_get_behavior_from_id },
            { "obj_set_model_extended", l_obj_set_model_extended },
            { "spawn_non_sync_object", l_spawn_object },
            { "spawn_sync_object", l_spawn_object },
            { "smlua_text_utils_get_language", l_get_language },
            { "get_date_and_time", l_get_date_and_time },
            { "hud_get_value", l_hud_get_value },
            { "hud_set_value", l_hud_set_value },
            { "warp_to_level", l_warp_to_level },
            { "warp_to_warpnode", l_warp_to_warpnode },
            { "warp_restart_level", l_warp_restart_level },
            { "warp_to_start_level", l_warp_to_start_level },
            { nullptr, nullptr },
        };
        lua_pushglobaltable(L);
        luaL_setfuncs(L, functions, 0);
        // What a mod may call and nothing here acts on yet: registering is taken, and said once.
        for (const char* name : { "hook_chat_command", "hook_on_sync_table_change",
                                  "hook_mod_menu_text", "hook_mod_menu_button", "hook_mod_menu_checkbox",
                                  "hook_mod_menu_slider", "hook_mod_menu_inputbox", "network_send", "network_send_to",
                                  "network_init_object", "network_send_object", "djui_hud_render_rect",
                                  "djui_hud_render_texture", "audio_sample_play", "audio_stream_play",
                                  "rom_hack_cam_set_collisions", "camera_set_use_course_specific_settings",
                                  "djui_hud_print_outlined_text", "djui_hud_set_adjusted_color" }) {
            lua_pushstring(L, name);
            lua_pushcclosure(L, l_not_yet, 1);
            lua_setfield(L, -2, name);
        }
        // sm64coopdx takes these from a mod: code read from text, and the collector's controls.
        for (const char* name : { "load", "loadfile", "loadstring", "dofile", "collectgarbage" }) {
            lua_pushnil(L);
            lua_setfield(L, -2, name);
        }
        lua_newtable(L);
        lua_pushcfunction(L, global_index);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_pop(L, 1);
    }

    // --- Mods ---

    int traceback(lua_State* L) {
        luaL_traceback(L, L, lua_tostring(L, 1), 1);
        return 1;
    }

    // Runs the function on the stack's top with the arguments under... over it, as lua_pcall does, and says a fault.
    bool call(lua_State* L, int arguments, int results, const std::string& what) {
        const int function = lua_gettop(L) - arguments;
        lua_pushcfunction(L, traceback);
        lua_insert(L, function);
        const bool good = lua_pcall(L, arguments, results, function) == LUA_OK;
        if (!good) {
            complain(what + ": " + (lua_tostring(L, -1) != nullptr ? lua_tostring(L, -1) : "a fault"));
            lua_pop(L, 1);
        }
        lua_remove(L, function);
        return good;
    }

    // A mod's name: its header's `-- name:` line, the header being the comment lines the file begins with, or else its
    // file's or folder's name.
    std::string mod_name(const std::filesystem::path& main, const std::string& fallback) {
        std::ifstream file{ main };
        for (std::string line; std::getline(file, line) && line.starts_with("--");) {
            if (const size_t at = line.find("name:"); at != std::string::npos) {
                std::string name = line.substr(at + 5);
                name.erase(0, name.find_first_not_of(" \t"));
                name.erase(name.find_last_not_of(" \t\r") + 1);
                if (!name.empty()) {
                    return name;
                }
            }
        }
        return fallback;
    }

    // Each mod has globals of its own, which fall back on the shared ones, as in sm64coopdx: two mods' `local`-less
    // names do not meet.
    void run_file(lua_State* L, const std::filesystem::path& file, int environment) {
        if (luaL_loadfilex(L, file.string().c_str(), "t") != LUA_OK) {
            say(file.filename().string() + ": " + lua_tostring(L, -1));
            lua_pop(L, 1);
            return;
        }
        lua_pushvalue(L, environment);
        lua_setupvalue(L, -2, 1);
        call(L, 0, 0, file.filename().string());
    }

    void load_mod(lua_State* L, const std::filesystem::path& path) {
        std::vector<std::filesystem::path> files;
        std::error_code error;
        if (std::filesystem::is_directory(path, error)) {
            if (!std::filesystem::exists(path / "main.lua", error)) {
                return;
            }
            for (const auto& entry : std::filesystem::directory_iterator{ path, error }) {
                if (entry.is_regular_file(error) && entry.path().extension() == ".lua") {
                    files.push_back(entry.path());
                }
            }
            std::sort(files.begin(), files.end());
        } else if (path.extension() == ".lua") {
            files.push_back(path);
        } else {
            return;
        }
        const std::string name = mod_name(std::filesystem::is_directory(path, error) ? path / "main.lua" : path, path.stem().string());
        say("loading " + name + " (" + path.filename().string() + ")");
        lua_pushstring(L, path.stem().string().c_str());
        lua_setfield(L, LUA_REGISTRYINDEX, "b3313.current_mod");

        lua_newtable(L); // the mod's globals
        lua_newtable(L);
        lua_pushglobaltable(L);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_pushvalue(L, -1);
        lua_setfield(L, -2, "_G");
        // The mod's own copies of the storage functions, which know whose file they keep.
        static const luaL_Reg storage[] = {
            { "mod_storage_save", l_storage_save },
            { "mod_storage_save_number", l_storage_save },
            { "mod_storage_save_bool", l_storage_save },
            { "mod_storage_load", l_storage_load },
            { "mod_storage_load_number", l_storage_load_number },
            { "mod_storage_load_bool", l_storage_load_bool },
            { "mod_storage_exists", l_storage_exists },
        };
        for (const luaL_Reg& entry : storage) {
            lua_pushstring(L, path.stem().string().c_str());
            lua_pushcclosure(L, entry.func, 1);
            lua_setfield(L, -2, entry.name);
        }
        const int environment = lua_gettop(L);
        for (const std::filesystem::path& file : files) {
            run_file(L, file, environment);
        }
        lua_pop(L, 1);
    }

    std::filesystem::path mods_folder() {
        if (const char* named = getenv("B3313_LUA_MODS")) {
            return named;
        }
        return std::filesystem::current_path() / "lua-mods";
    }

    void call_event(Event event, int arguments);

    void start(uint8_t* rdram) {
        game_rdram = rdram;
        const std::filesystem::path folder = mods_folder();
        std::error_code error;
        if (!std::filesystem::is_directory(folder, error)) {
            return; // no mods: no Lua state at all
        }
        std::vector<std::filesystem::path> mods;
        for (const auto& entry : std::filesystem::directory_iterator{ folder, error }) {
            mods.push_back(entry.path());
        }
        if (mods.empty()) {
            return;
        }
        std::sort(mods.begin(), mods.end());
        storage_folder = folder.parent_path() / "lua-storage";

        // The players this game has none of: Marios and controllers of zeros.
        std::memset(rdram + (spare_begin - 0x80000000U), 0, spare_end - spare_begin);

        state = luaL_newstate();
        lua_State* L = state;
        for (const auto& [name, open] : std::initializer_list<std::pair<const char*, lua_CFunction>>{
                 { "_G", luaopen_base },
                 { LUA_MATHLIBNAME, luaopen_math },
                 { LUA_STRLIBNAME, luaopen_string },
                 { LUA_TABLIBNAME, luaopen_table },
                 { LUA_COLIBNAME, luaopen_coroutine },
                 { LUA_UTF8LIBNAME, luaopen_utf8 },
             }) {
            luaL_requiref(L, name, open, 1);
            lua_pop(L, 1);
        }
        luaL_newmetatable(L, cobject_name);
        static const luaL_Reg meta[] = {
            { "__index", cobject_index }, { "__newindex", cobject_newindex }, { "__eq", cobject_eq },
            { "__len", cobject_len },     { "__tostring", cobject_tostring }, { nullptr, nullptr },
        };
        luaL_setfuncs(L, meta, 0);
        lua_pop(L, 1);
        lua_newtable(L);
        lua_setfield(L, LUA_REGISTRYINDEX, custom_fields_key);
        lua_newtable(L);
        lua_setfield(L, LUA_REGISTRYINDEX, custom_values_key);

        type_mario = type_index("MarioState");
        type_object = type_index("Object");
        type_controller = type_index("Controller");
        type_lakitu = type_index("LakituState");
        type_hud = type_index("HudDisplay");
        type_vec3f = type_index("Vec3f");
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
            say(std::string{ "the prelude: " } + lua_tostring(L, -1));
            lua_pop(L, 1);
        }
        for (const std::filesystem::path& mod : mods) {
            load_mod(L, mod);
        }
        lua_pushnil(L);
        lua_setfield(L, LUA_REGISTRYINDEX, "b3313.current_mod");
        call_event(ON_MODS_LOADED, 0);
    }

    // --- Events ---

    // Calls each of an event's callbacks with the arguments on the stack's top, which it takes off. With `result`,
    // the first value a callback returns that is not nil is left on the stack; else nothing is.
    bool call_event_for_result(Event event, int arguments) {
        lua_State* L = state;
        const int first = lua_gettop(L) - arguments + 1;
        lua_pushnil(L);
        const int result = lua_gettop(L);
        bool have_result = false;
        for (const int callback : callbacks.at(event)) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, callback);
            for (int i = 0; i < arguments; i++) {
                lua_pushvalue(L, first + i);
            }
            if (call(L, arguments, 1, event_names[event])) {
                if (!have_result && !lua_isnil(L, -1)) {
                    lua_replace(L, result);
                    have_result = true;
                } else {
                    lua_pop(L, 1);
                }
            }
        }
        if (have_result) {
            lua_copy(L, result, first);
            lua_settop(L, first);
        } else {
            lua_settop(L, first - 1);
        }
        return have_result;
    }

    void call_event(Event event, int arguments) {
        if (call_event_for_result(event, arguments)) {
            lua_pop(state, 1);
        }
    }

    void push_local_mario() {
        push_struct(state, type_mario, mario_states);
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
} // namespace

const uint8_t* a2ae_lua::skip_function() {
    return &skip_flag;
}

void a2ae_lua::clear_skip() {
    skip_flag = 0;
}

std::span<const a2ae_lua::GameHook> a2ae_lua::game_hooks() {
    static const std::vector<GameHook> hooks = hook_list();
    return hooks;
}

void a2ae_lua::run_frame(uint8_t* rdram, recomp_context* ctx) {
    if (state == nullptr) {
        return;
    }
    game_rdram = rdram;
    recomp_context* const outer = game_ctx;
    game_ctx = ctx;
    call_event(UPDATE, 0);
    game_ctx = outer;
}

void a2ae_lua::run_game_hook(uint8_t* rdram, recomp_context* ctx, size_t hook) {
    game_rdram = rdram;
    recomp_context* const outer = game_ctx;
    game_ctx = ctx;
    if (hook == GameLoopBegin && !mods_loaded) {
        mods_loaded = true;
        start(rdram);
    }
    if (state == nullptr) {
        game_ctx = outer;
        return;
    }
    lua_State* L = state;
    switch (hook) {
    case MarioUpdateBegin:
        action_rounds = 0;
        push_local_mario();
        call_event(BEFORE_MARIO_UPDATE, 1);
        break;
    case MarioUpdateEnd:
        push_local_mario();
        call_event(MARIO_UPDATE, 1);
        break;
    case SetActionBegin:
        // (m, action, argument): a callback that returns an action has Mario take that one.
        push_struct(L, type_mario, static_cast<uint32_t>(ctx->r4));
        lua_pushinteger(L, static_cast<uint32_t>(ctx->r5));
        lua_pushinteger(L, static_cast<uint32_t>(ctx->r6));
        if (call_event_for_result(BEFORE_SET_MARIO_ACTION, 3)) {
            if (lua_isinteger(L, -1) != 0 && lua_tointeger(L, -1) > 1) {
                ctx->r5 = reg(static_cast<uint32_t>(lua_tointeger(L, -1)));
            } else if (lua_isinteger(L, -1) != 0 && lua_tointeger(L, -1) == 1) {
                skip_function_with(ctx, 0);
            }
            lua_pop(L, 1);
        }
        break;
    case SetActionEnd:
        push_local_mario();
        call_event(ON_SET_MARIO_ACTION, 1);
        break;
    case LevelInitEnd: call_level_event(ON_LEVEL_INIT); break;
    case AfterWarpEnd:
        call_level_event(ON_WARP);
        call_event(ON_SYNC_VALID, 0);
        break;
    case HudRenderEnd:
        call_event(ON_HUD_RENDER_BEHIND, 0);
        call_event(ON_HUD_RENDER, 0);
        break;
    case InteractionsEnd:
        push_local_mario();
        call_event(ON_INTERACTIONS, 1);
        break;
    case ObjectUpdateBegin: before_object_update(); break;
    case ObjectUpdateEnd: after_object_update(); break;
    case GroundStepBegin:
    case AirStepBegin:
    case WaterStepBegin:
    case HangStepBegin:
        // BEFORE_PHYS_STEP(m, step type, step argument): the types are sm64coopdx's STEP_TYPE_GROUND (1) to
        // STEP_TYPE_HANG (4), and only the air step has an argument.
        push_struct(L, type_mario, static_cast<uint32_t>(ctx->r4));
        lua_pushinteger(L, static_cast<lua_Integer>(hook - GroundStepBegin) + 1);
        lua_pushinteger(L, hook == AirStepBegin ? static_cast<uint32_t>(ctx->r5) : 0);
        if (call_event_for_result(BEFORE_PHYS_STEP, 3)) {
            if (lua_isinteger(L, -1) != 0) {
                skip_function_with(ctx, static_cast<uint32_t>(lua_tointeger(L, -1)));
            }
            lua_pop(L, 1);
        }
        break;
    case PlaySoundBegin:
        // ON_PLAY_SOUND(sound, position): a sound returned is played in its place, and NO_SOUND (0) plays none.
        lua_pushinteger(L, static_cast<uint32_t>(ctx->r4));
        push_struct(L, type_vec3f, static_cast<uint32_t>(ctx->r5));
        if (call_event_for_result(ON_PLAY_SOUND, 2)) {
            if (lua_isinteger(L, -1) != 0 && lua_tointeger(L, -1) == 0) {
                skip_function_with(ctx, 0);
            } else if (lua_isinteger(L, -1) != 0) {
                ctx->r4 = reg(static_cast<uint32_t>(lua_tointeger(L, -1)));
            }
            lua_pop(L, 1);
        }
        break;
    case TriggerWarpBegin:
        // level_trigger_warp(m, warpOp): a death is one of two of its operations.
        if (const auto op = static_cast<uint32_t>(ctx->r5); op == warp_op_death || op == warp_op_warp_floor) {
            push_struct(L, type_mario, static_cast<uint32_t>(ctx->r4));
            if (call_event_for_result(ON_DEATH, 1)) {
                if (lua_isboolean(L, -1) && lua_toboolean(L, -1) == 0) {
                    skip_function_with(ctx, 0);
                }
                lua_pop(L, 1);
            }
        }
        break;
    default:
        if (hook >= ActionGroupFirst && hook < InteractFirst) {
            // The game is about to run Mario's action by its group's function: an action a mod hooked is run by
            // the mod's function instead, whose true has the game look at Mario's action again this frame.
            const auto m = static_cast<uint32_t>(ctx->r4);
            if (++action_rounds > action_rounds_most) {
                complain("Mario's action kept asking for a change a mod refused: this frame's actions were ended");
                skip_function_with(ctx, 0);
            } else if (const auto found = action_hooks.find(read_u32(m + mario_action_offset)); found != action_hooks.end()) {
                lua_rawgeti(L, LUA_REGISTRYINDEX, found->second);
                push_struct(L, type_mario, m);
                uint32_t again = 0;
                if (call(L, 1, 1, "a Mario action")) {
                    again = lua_isinteger(L, -1) != 0 ? static_cast<uint32_t>(lua_tointeger(L, -1) != 0) : static_cast<uint32_t>(lua_toboolean(L, -1));
                    lua_pop(L, 1);
                }
                skip_function_with(ctx, again);
            }
        } else if (hook >= InteractFirst) {
            if ((hook - InteractFirst) % 2 == 0) {
                // ALLOW_INTERACT(m, object, type): false and the game does not interact.
                push_struct(L, type_mario, static_cast<uint32_t>(ctx->r4));
                push_struct(L, type_object, static_cast<uint32_t>(ctx->r6));
                lua_pushinteger(L, static_cast<uint32_t>(ctx->r5));
                if (call_event_for_result(ALLOW_INTERACT, 3)) {
                    const bool refused = lua_isboolean(L, -1) && lua_toboolean(L, -1) == 0;
                    lua_pop(L, 1);
                    if (refused) {
                        skip_function_with(ctx, 0);
                        break;
                    }
                }
                interactions.push_back(
                    { static_cast<uint32_t>(ctx->r4), static_cast<uint32_t>(ctx->r5), static_cast<uint32_t>(ctx->r6) });
            } else if (!interactions.empty()) {
                const Interaction interaction = interactions.back();
                interactions.pop_back();
                if (static_cast<uint32_t>(ctx->r2) != 0) {
                    // ON_INTERACT(m, object, type, whether it acted)
                    push_struct(L, type_mario, interaction.mario);
                    push_struct(L, type_object, interaction.object);
                    lua_pushinteger(L, interaction.type);
                    lua_pushboolean(L, 1);
                    call_event(ON_INTERACT, 4);
                }
            }
        }
        break;
    }
    game_ctx = outer;
}
