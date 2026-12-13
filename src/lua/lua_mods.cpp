// Lua mods (lua_api.h): the Lua state, the mods loaded into it, sm64coopdx's hooks called from the game's functions,
// its structs read and written in the console's memory, and the game's functions called from Lua.

#include "game_font.h"
#include "lua_api.h"
#include "lua_draw.h"
#include "lua_modlist.h"
#include "lua_net.h"
#include "lua_overlay.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

// Lua is built as C++ here (CMakeLists.txt), so its names are C++'s.
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include "librecomp/game.hpp"
#include "librecomp/overlays.hpp"
#include "sm64.h"

extern "C" recomp_func_t* get_function(int32_t addr);

// The one change to Lua (third_party/lua/src/lstrlib.c): what its pattern matcher calls every so many steps.
extern void (*b3313_lua_pattern_check)(lua_State* L);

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
    namespace draw = a2ae_lua::draw;
    namespace modlist = a2ae_lua::modlist;
    namespace overlay = a2ae_lua::overlay;
    namespace net = a2ae_lua::net;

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

    // The events this program calls: a mod that hooks another is marked partial in the list, as nothing here calls
    // it. Each one a hook in run_game_hook, run_frame or start calls; keep this in step with them.
    constexpr Event events_called[] = {
        UPDATE,
        ON_PLAYER_CONNECTED, // these four only in a session that shares the mod (lua_net.h)
        ON_PLAYER_DISCONNECTED,
        JOINED_GAME,
        ON_PACKET_RECEIVE,
        MARIO_UPDATE,
        BEFORE_MARIO_UPDATE,
        ON_SET_MARIO_ACTION,
        BEFORE_SET_MARIO_ACTION,
        BEFORE_PHYS_STEP,
        ON_HUD_RENDER,
        ON_HUD_RENDER_BEHIND,
        ALLOW_INTERACT,
        ON_INTERACT,
        ON_INTERACTIONS,
        ON_LEVEL_INIT,
        ON_WARP,
        BEFORE_WARP,
        ON_SYNC_VALID,
        ON_OBJECT_LOAD,
        ON_OBJECT_UNLOAD,
        ON_SET_CAMERA_MODE,
        ON_CHANGE_CAMERA_ANGLE,
        ON_SCREEN_TRANSITION,
        ON_DIALOG,
        ON_DEATH,
        USE_ACT_SELECT,
        ALLOW_HAZARD_SURFACE,
        ALLOW_FORCE_WATER_ACTION,
        ON_PLAY_SOUND,
        ON_MODS_LOADED,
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
        HudRenderBegin,
        InteractionsEnd,
        TriggerWarpBegin,
        ObjectUpdateBegin,
        ObjectUpdateEnd,
        GroundStepBegin,
        AirStepBegin,
        WaterStepBegin,
        HangStepBegin,
        PlaySoundBegin,
        FrameListEndBegin,
        ControllersEnd,
        GravityBegin,
        LavaBoostBegin, // the four hazards, in the order of hazard_types
        QuicksandBegin,
        HorizontalWindBegin,
        VerticalWindBegin,
        WindyGroundBegin,
        WaterPlungeBegin,
        ObjectUnloadBegin,
        ObjectLoadEnd,
        CameraModeBegin,
        CameraAngleBegin,
        ScreenTransitionBegin,
        InitiateWarpBegin,
        DialogBegin, // three ways the game opens a dialog
        DialogInvertedBegin,
        DialogResponseBegin,
        ActSelectEnd,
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
            { "init_mario_after_warp", true },       { "render_hud", false },        { "mario_process_interactions", true },
            { "level_trigger_warp", false },
            { "cur_obj_update", false },             { "cur_obj_update", true },
            { "perform_ground_step", false },        { "perform_air_step", false },
            { "perform_water_step", false },         { "perform_hanging_step", false },
            { "play_sound", false },
            { "end_master_display_list", false }, { "read_controller_inputs", true },
            { "apply_gravity", false },           { "check_lava_boost", false },
            { "mario_update_quicksand", false },  { "check_horizontal_wind", false },
            { "apply_vertical_wind", false },     { "mario_update_windy_ground", false },
            { "set_water_plunge_action", false },
            { "unload_object", false },           { "create_object", true },
            { "set_camera_mode", false },         { "set_cam_angle", false },
            { "play_transition", false },         { "initiate_warp", false },
            { "create_dialog_box", false },       { "create_dialog_inverted_box", false },
            { "create_dialog_box_with_response", false }, { "lvl_set_current_level", true },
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
    constexpr uint32_t display_list_head = 0x8033B06C; // gDisplayListHead
    constexpr uint32_t gfx_pool_end = 0x8033B070;    // gGfxPoolEnd
    constexpr uint32_t fov_state = 0x8033C5A0;       // sFOVState: the camera's field of view is the float at 4
    constexpr uint32_t dialog_id = 0x80331484;       // gDialogID, s16
    constexpr uint32_t global_sound_source = 0x803331F0; // gGlobalSoundSource: where a sound with no place is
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
    uint16_t type_surface = 0;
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

    // What mods print and what this layer says of them goes to the program's output, to log.txt in the mods folder (a
    // windowed program has no output a player sees), and to the log in the list over the game. A fault is a line a
    // mod's script failed with.
    std::ofstream log_file;

    void say(const std::string& line, bool is_fault = false) {
        printf("lua: %s\n", line.c_str());
        fflush(stdout);
        if (log_file.is_open()) {
            log_file << line << '\n';
            log_file.flush();
        }
        overlay::log(line, is_fault);
    }

    // What comes again and again, as a hook runs every frame, is said once.
    void complain(const std::string& what, bool is_fault = false) {
        static std::map<std::string, int> said;
        if (++said[what] == 1) {
            say(what, is_fault);
        }
    }

    // Where in a mod's file the function now running was called from, as Lua begins a fault's text: "mod/file.lua:12: ".
    std::string place(lua_State* L) {
        luaL_where(L, 1);
        std::string at = lua_tostring(L, -1);
        lua_pop(L, 1);
        return at;
    }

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
            add({ value, false });
        }

        void number(float value) {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof bits);
            add({ bits, true });
        }

        // The console's calling convention: the first four words in $a0 to $a3 and the rest on the stack, but floats
        // that come first, at most two, in $f12 and $f14.
        void run(int32_t function) {
            constexpr size_t in_registers = 4;
            constexpr uint32_t frame = 0x40;
            recomp_context& ctx = *game_ctx;
            const uint32_t sp = (free_below - frame - 4 * static_cast<uint32_t>(used)) & ~7U;
            gpr* const registers[in_registers] = { &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7 };
            bool floats_lead = true;
            for (size_t i = 0; i < used; i++) {
                floats_lead = floats_lead && slots.at(i).is_float;
                if (floats_lead && i < 2) {
                    (i == 0 ? ctx.f12 : ctx.f14).u32l = slots.at(i).bits;
                } else if (i < in_registers) {
                    *registers[i] = reg(slots.at(i).bits);
                } else {
                    write_u32(sp + 4 * static_cast<uint32_t>(i), slots.at(i).bits);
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
        // No function of the game's takes more words than this; one past them is left out.
        static constexpr size_t most_slots = 16;
        void add(Slot slot) {
            if (used < most_slots) {
                slots.at(used++) = slot;
            }
        }
        std::array<Slot, most_slots> slots{};
        size_t used = 0;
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

    // A vector a mod gives a game function as a Lua table is put in one of a ring of places of this program's own,
    // as sm64coopdx has for them: the game may keep its address past the call (play_sound keeps its position's).
    constexpr uint32_t vector_ring = spare_begin + 0x9000;
    constexpr uint32_t vector_ring_places = 64;
    constexpr uint32_t vector_place_size = 16;
    uint32_t vectors_placed = 0;

    // A game function called from Lua: its description and its address are the closure's.
    int call_game_function(lua_State* L) {
        const auto* function = static_cast<const FunctionInfo*>(lua_touserdata(L, lua_upvalueindex(1)));
        const auto address = static_cast<int32_t>(lua_tointeger(L, lua_upvalueindex(2)));
        if (game_ctx == nullptr) {
            return luaL_error(L, "%s was called while the game is not running", function->name);
        }
        GameCall call;
        std::array<VectorArgument, sizeof(FunctionInfo::args) / sizeof(ArgInfo)> vectors{};
        size_t vector_count = 0;
        for (int i = 0; i < function->arg_count; i++) {
            const ArgInfo& arg = function->args[i];
            const int index = i + 1;
            switch (arg.kind) {
            case Kind::F32: call.number(static_cast<float>(lua_tonumber(L, index))); break;
            case Kind::Pointer: {
                const TypeInfo& type = data::types[arg.type];
                if (lua_istable(L, index) && is_vector(type)) {
                    const VectorArgument vector{ index, vector_ring + vectors_placed++ % vector_ring_places * vector_place_size,
                                                 vector_element(type) };
                    vector_to_memory(L, vector);
                    vectors.at(vector_count++) = vector;
                    call.integer(vector.address);
                } else if (const uint32_t address = to_address(L, index); readable(address, 4)) {
                    call.integer(address);
                } else {
                    // sm64coopdx's own functions look at a nil they are given and return. The console's read
                    // through it, which stops the game, so here the function is not called at all.
                    complain(place(L) + function->name + ": argument " + std::to_string(index) + " is no " + type.name +
                             ", so the game's function was not called");
                    return 0;
                }
                break;
            }
            case Kind::Opaque:
                if (lua_istable(L, index)) {
                    // A pointer the game's headers give no type but its numbers', such as play_sound's `f32 *pos`,
                    // and a mod gives sm64coopdx's vector for: three floats, as nearly all of them are.
                    const VectorArgument vector{ index, vector_ring + vectors_placed++ % vector_ring_places * vector_place_size, Kind::F32 };
                    vector_to_memory(L, vector);
                    vectors.at(vector_count++) = vector;
                    call.integer(vector.address);
                } else {
                    call.integer(to_address(L, index));
                }
                break;
            case Kind::String: call.integer(lua_isstring(L, index) != 0 ? call.string(lua_tostring(L, index)) : 0); break;
            default: call.integer(static_cast<uint32_t>(to_integer(L, index))); break;
            }
        }
        call.run(address);
        for (size_t i = 0; i < vector_count; i++) {
            vector_from_memory(L, vectors.at(i));
        }
        // The game's vector functions (vec3f_copy and its kin) return a pointer that stands for the vector they
        // wrote, their first argument: a mod gets its table back, as sm64coopdx gives it.
        if (function->ret.kind == Kind::Opaque && vector_count > 0 && vectors.at(0).index == 1) {
            lua_pushvalue(L, 1);
            return 1;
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
    // Marks the mod whose code is running partial: it uses `what`, which is not here (below, under Mods).
    void note_missing(lua_State* L, const std::string& what);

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
                note_missing(L, name);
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

    bool call(lua_State* L, int arguments, int results, const char* what);
    std::string storage_mod(lua_State* L);
    std::filesystem::path storage_file(const std::string& mod);
    std::map<std::string, std::string> read_storage(const std::string& mod);
    int l_get_active_mod(lua_State* L);
    int l_get_mod_files(lua_State* L);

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

    // --- Drawing (lua_draw.h) ---

    // What a mod has set for its drawing. sm64coopdx puts it back to this before each mod's function that draws, so
    // that nothing one mod sets is left for the next.
    constexpr lua_Integer resolution_n64 = 1;
    constexpr draw::Color hud_white{ 255, 255, 255, 255 };
    struct HudState {
        lua_Integer resolution = 0; // RESOLUTION_DJUI
        lua_Integer font = 0;       // FONT_NORMAL
        draw::Color color = hud_white;
        float align_x = 0; // how much of a line's width, and of the text's height, lies before the place given
        float align_y = 0;
    };
    HudState hud;
    bool hud_hidden = false; // hud_hide: the game's own HUD is not drawn

    void reset_hud() {
        hud = {};
    }

    // How much of the game's screen one unit of the mod's is. RESOLUTION_N64 is the game's own screen, 320 by 240.
    // RESOLUTION_DJUI is sm64coopdx's unit: the window's pixels over a scale it picks by the window's height (a
    // quarter of the height over 240, to the nearest half, from a half to one and a half), so that a window 1080 high
    // is 1080 units high and one 480 high is 960. Here that is the game's picture, four units wide for three high.
    float hud_unit() {
        if (hud.resolution == resolution_n64) {
            return 1.0F;
        }
        constexpr float least_scale = 0.5F;
        constexpr float most_scale = 1.5F;
        const float window = static_cast<float>(std::max(overlay::window_height(), static_cast<int>(draw::screen_height)));
        const float scale = std::clamp(std::round(window / draw::screen_height / 4 * 2) / 2, least_scale, most_scale);
        return draw::screen_height * scale / window;
    }

    // One of sm64coopdx's fonts as this program's one font shows it, for a scale of 1: how large the font's pixel is
    // across and down (sm64coopdx's letters are narrower for their height than this font's, so text that is to be as
    // wide and as high as there has two sizes), how far under the place given the letters begin, how far apart lines
    // are, how high sm64coopdx counts a line, and whether it is one of the HUD's fonts: capitals alone, each as wide
    // as the next, with the game's star and coin among them.
    struct HudFont {
        draw::Size pixel;
        float top;
        float line;
        float height;
        bool is_hud;
    };
    constexpr float hud_advance = 12;

    const HudFont& hud_font() {
        static constexpr HudFont normal{ { 1.9F, 2.5F }, 4, 26, 32, false };
        static constexpr HudFont menu{ { 3.6F, 4.8F }, 8, 44.8F, 60.8F, false };
        static constexpr HudFont hud_letters{ { 2, 2 }, 0, 20, 16, true };
        static constexpr HudFont custom_hud{ { 2, 2 }, 0, 22.4F, 22.4F, true };
        static constexpr HudFont legacy{ { 0.95F, 1.25F }, 2, 13, 16, false }; // the normal font at half its size
        switch (hud.font) {
        case -1: return legacy;
        case 1: return menu;
        case 2: return hud_letters;
        case 4:
        case 5: return custom_hud;
        default: return normal;
        }
    }

    float number_at(lua_State* L, int index) {
        return static_cast<float>(lua_tonumber(L, index));
    }

    int l_screen_width(lua_State* L) {
        lua_pushnumber(L, draw::screen_width / hud_unit());
        return 1;
    }

    int l_screen_height(lua_State* L) {
        lua_pushnumber(L, draw::screen_height / hud_unit());
        return 1;
    }

    int l_set_resolution(lua_State* L) {
        hud.resolution = to_integer(L, 1);
        return 0;
    }

    int l_get_resolution(lua_State* L) {
        lua_pushinteger(L, hud.resolution);
        return 1;
    }

    int l_set_font(lua_State* L) {
        hud.font = to_integer(L, 1);
        return 0;
    }

    int l_get_font(lua_State* L) {
        lua_pushinteger(L, hud.font);
        return 1;
    }

    // djui_hud_set_color(r, g, b, a)
    int l_set_color(lua_State* L) {
        const auto part = [L](int index) {
            return static_cast<uint8_t>(std::clamp<int64_t>(lua_isnoneornil(L, index) ? 255 : to_integer(L, index), 0, 255));
        };
        hud.color = { part(1), part(2), part(3), part(4) };
        return 0;
    }

    int l_reset_color(lua_State* /*L*/) {
        hud.color = hud_white;
        return 0;
    }

    int l_get_color(lua_State* L) {
        lua_newtable(L);
        for (const auto& [name, value] : std::initializer_list<std::pair<const char*, uint8_t>>{
                 { "r", hud.color.r }, { "g", hud.color.g }, { "b", hud.color.b }, { "a", hud.color.a } }) {
            lua_pushinteger(L, value);
            lua_setfield(L, -2, name);
        }
        return 1;
    }

    // djui_hud_set_text_alignment(across, down): 0, a half or 1 of each line's width and of the text's height.
    int l_set_text_alignment(lua_State* L) {
        hud.align_x = number_at(L, 1);
        hud.align_y = number_at(L, 2);
        return 0;
    }

    // The text a mod gave as its first argument, as the font chosen shows it: the HUD's fonts have capitals alone,
    // and a times sign where other fonts have @.
    std::string hud_text(lua_State* L) {
        std::string text = lua_tostring(L, 1) != nullptr ? lua_tostring(L, 1) : "";
        if (hud_font().is_hud) {
            std::transform(text.begin(), text.end(), text.begin(),
                           [](unsigned char c) { return c == '@' ? 'x' : static_cast<char>(std::toupper(c)); });
        }
        return text;
    }

    std::vector<std::string_view> lines_of(std::string_view text) {
        std::vector<std::string_view> lines;
        for (size_t at = 0; at <= text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size());
            lines.push_back(text.substr(at, end - at));
            at = end + 1;
        }
        return lines;
    }

    // A line's width at a scale of 1, without its colour marks.
    float line_width(std::string_view line, const HudFont& font) {
        const std::string plain = draw::unmarked(line);
        return font.is_hud ? hud_advance * static_cast<float>(plain.size()) : draw::text_width(plain, font.pixel.x);
    }

    // The address the game's lists name one of its HUD's pictures by: the pictures are in two tables of the game's
    // (main_hud_lut and main_hud_camera_lut), and 0 is given while the game has not loaded them.
    uint32_t hud_picture(lua_Integer table, lua_Integer index) {
        constexpr uint32_t tables[] = { 0x02007700, 0x02007C7C };
        const uint32_t pictures = table >= 0 && table < static_cast<lua_Integer>(std::size(tables)) ? to_virtual(tables[table]) : 0;
        return pictures != 0 && index >= 0 ? read_u32(pictures + 4 * static_cast<uint32_t>(index)) : 0;
    }

    // Where the game's HUD table (main_hud_lut, as the US version lays it out) keeps a character's picture: its digits,
    // its letters (the US game has no J, Q, V, X or Z, whose places are empty), the times sign (written x here, from
    // sm64coopdx's @), the coin ($), the star (*) and the two quotes; -1 for a character it has no place for.
    lua_Integer hud_index(char c) {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'A' && c <= 'Z') {
            return 10 + (c - 'A');
        }
        switch (c) {
        case 'x': return 50;
        case '$': return 51;
        case '*': return 53;
        case '\'': return 56;
        case '"': return 57;
        default: return -1;
        }
    }

    constexpr uint32_t hud_picture_side = 16;

    // A line in one of the HUD's fonts: each character in the middle of a place as wide as the next, drawn with the
    // game's own picture of it where the game has one, as sm64coopdx draws FONT_HUD, and else in this program's font.
    void draw_hud_line(std::string_view line, float x, float y, float size, draw::Color color) {
        constexpr auto side = static_cast<float>(hud_picture_side);
        const HudFont& font = hud_font();
        const draw::Size pixel{ font.pixel.x * size, font.pixel.y * size };
        for (const char c : draw::unmarked(line)) {
            const lua_Integer index = hud_index(c);
            if (const uint32_t image = index >= 0 ? hud_picture(0, index) : 0; image != 0) {
                draw::texture(image, static_cast<int>(side), x - (side - hud_advance) / 2 * size, y, side * size, side * size, color);
            } else if (c != ' ' && c != '*' && c != '$') {
                const std::string_view glyph{ &c, 1 };
                const float wide = draw::text_width(glyph, pixel.x) - pixel.x;
                draw::text(glyph, x + (hud_advance * size - wide) / 2, y, pixel, color);
            }
            x += hud_advance * size;
        }
    }

    // The game's HUD art for the menu (overlay::HudArt): each picture's texels as its memory holds them now.
    overlay::HudArt read_hud_art() {
        const auto picture = [](char c) {
            std::vector<uint16_t> texels;
            const lua_Integer index = hud_index(c);
            const uint32_t image = index >= 0 ? hud_picture(0, index) : 0;
            if (image == 0) {
                return texels;
            }
            const uint32_t at = to_virtual(image);
            texels.resize(static_cast<size_t>(hud_picture_side) * hud_picture_side);
            for (size_t texel = 0; texel < texels.size(); texel++) {
                texels[texel] = read_u16(at + 2 * static_cast<uint32_t>(texel));
            }
            return texels;
        };
        overlay::HudArt art;
        for (char c = 'A'; c <= 'Z'; c++) {
            if (std::vector<uint16_t> texels = picture(c); !texels.empty()) {
                art.letters.emplace(c, std::move(texels));
            }
        }
        art.star = picture('*');
        return art;
    }

    // Text at a place of the game's screen, a unit of the mod's being `size` of the game's pixels: its lines, its
    // colour marks, and the alignment the mod set.
    void draw_hud_text(const std::string& text, float x, float y, float size, draw::Color color) {
        const HudFont& font = hud_font();
        const std::vector<std::string_view> lines = lines_of(text);
        y += (font.top - font.line * static_cast<float>(lines.size()) * hud.align_y) * size;
        for (const std::string_view line : lines) {
            const float left = x - line_width(line, font) * size * hud.align_x;
            if (font.is_hud) {
                draw_hud_line(line, left, y, size, color);
            } else {
                draw::marked_text(line, left, y, { font.pixel.x * size, font.pixel.y * size }, color);
            }
            y += font.line * size;
        }
    }

    // djui_hud_measure_text(text): its widest line's width and its height, at a scale of 1.
    int l_measure_text(lua_State* L) {
        const std::string text = hud_text(L);
        const HudFont& font = hud_font();
        const std::vector<std::string_view> lines = lines_of(text);
        float width = 0;
        for (const std::string_view line : lines) {
            width = std::max(width, line_width(line, font));
        }
        lua_pushnumber(L, width);
        lua_pushnumber(L, font.height + font.line * static_cast<float>(lines.size() - 1));
        return 2;
    }

    // djui_hud_print_text(text, x, y, scale) with its place at the second argument; the interpolated form gives the
    // place it had the frame before first, and is drawn where it is now.
    void print_text_from(lua_State* L, int place_at) {
        const float unit = hud_unit();
        draw_hud_text(hud_text(L), number_at(L, place_at) * unit, number_at(L, place_at + 1) * unit,
                      number_at(L, place_at + 2) * unit, hud.color);
    }

    int l_print_text(lua_State* L) {
        print_text_from(L, 2);
        return 0;
    }

    int l_print_text_interpolated(lua_State* L) {
        print_text_from(L, 5);
        return 0;
    }

    // djui_hud_print_outlined_text(text, x, y, scale, r, g, b, outlineDarkness): the text in that colour over itself
    // in a darker one, a pixel of the font to each side.
    int l_print_outlined_text(lua_State* L) {
        const std::string text = hud_text(L);
        const float unit = hud_unit();
        const float x = number_at(L, 2) * unit;
        const float y = number_at(L, 3) * unit;
        const float size = number_at(L, 4) * unit;
        const HudFont& font = hud_font();
        const float darkness = lua_isnoneornil(L, 8) ? 0.25F : number_at(L, 8);
        const auto shade = [&](float by) {
            const auto part = [&](int index) { return static_cast<uint8_t>(std::clamp(number_at(L, index) * by, 0.0F, 255.0F)); };
            return draw::Color{ part(5), part(6), part(7), hud.color.a };
        };
        for (const auto& [dx, dy] : std::initializer_list<std::pair<float, float>>{ { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } }) {
            draw_hud_text(text, x + dx * font.pixel.x * size, y + dy * font.pixel.y * size, size, shade(darkness));
        }
        draw_hud_text(text, x, y, size, shade(1));
        return 0;
    }

    // djui_hud_render_rect(x, y, width, height), and its interpolated form as the text's.
    void render_rect_from(lua_State* L, int place_at) {
        const float unit = hud_unit();
        draw::rect(number_at(L, place_at) * unit, number_at(L, place_at + 1) * unit, number_at(L, place_at + 2) * unit,
                   number_at(L, place_at + 3) * unit, hud.color);
    }

    int l_render_rect(lua_State* L) {
        render_rect_from(L, 1);
        return 0;
    }

    int l_render_rect_interpolated(lua_State* L) {
        render_rect_from(L, 5);
        return 0;
    }

    // djui_hud_render_texture(texture, x, y, scaleW, scaleH), and its interpolated form with the place it has now at
    // the sixth argument. The textures there are here are the game's own HUD pictures, which gTextures names (the
    // prelude gives each the table of pictures it is in and its place there); a mod's own are DynOS's, and not drawn.
    void render_texture_from(lua_State* L, int place_at) {
        if (!lua_istable(L, 1) || lua_getfield(L, 1, "_table") != LUA_TNUMBER) {
            complain("djui_hud_render_texture draws the game's own HUD pictures (gTextures) only");
            return;
        }
        const auto field = [L](const char* name) {
            lua_getfield(L, 1, name);
            const lua_Integer value = lua_tointeger(L, -1);
            lua_pop(L, 1);
            return value;
        };
        const uint32_t image = hud_picture(field("_table"), field("_index"));
        if (image == 0) {
            return;
        }
        const float unit = hud_unit();
        const auto side = static_cast<float>(field("width"));
        draw::texture(image, static_cast<int>(side), number_at(L, place_at) * unit, number_at(L, place_at + 1) * unit,
                      side * number_at(L, place_at + 2) * unit, side * number_at(L, place_at + 3) * unit, hud.color);
    }

    int l_render_texture(lua_State* L) {
        render_texture_from(L, 2);
        return 0;
    }

    int l_render_texture_interpolated(lua_State* L) {
        render_texture_from(L, 6);
        return 0;
    }

    // djui_hud_world_pos_to_screen_pos(pos, out): where a place in the level is on the screen drawn on, by the
    // camera's place, where it looks and its field of view as the game has them. False for a place behind the camera.
    // The camera's field of view as the game has it, in degrees.
    double camera_fov() {
        constexpr double default_fov = 45;
        const double fov = read_f32(fov_state + 4);
        return fov > 0 ? fov : default_fov;
    }

    // Where a place in the level is on the screen drawn on, in the game's pixels, and how far ahead of the camera, by
    // the camera's place, where it looks and its field of view as the game has them. A place behind the camera is
    // given as if it were one unit ahead, with its depth as it is. None while the camera is nowhere yet, or looks
    // straight up or down.
    struct OnScreen {
        double x, y, depth;
    };
    std::optional<OnScreen> to_screen(const std::array<double, 3>& place) {
        static const uint32_t camera_pos = lakitu_state + offset_of("LakituState", "pos");
        static const uint32_t camera_focus = lakitu_state + offset_of("LakituState", "focus");
        constexpr double aspect = 4.0 / 3.0;
        std::array<double, 3> forward{};
        std::array<double, 3> offset{};
        for (uint32_t axis = 0; axis < 3; axis++) {
            const double eye = read_f32(camera_pos + 4 * axis);
            forward.at(axis) = read_f32(camera_focus + 4 * axis) - eye;
            offset.at(axis) = place.at(axis) - eye;
        }
        const double length = std::hypot(forward[0], forward[1], forward[2]);
        const double flat = std::hypot(forward[0], forward[2]);
        if (length == 0 || flat == 0) {
            return std::nullopt;
        }
        for (double& part : forward) {
            part /= length;
        }
        // To the camera's right, and up from where it looks: the game's x grows to the left of one facing its z.
        const std::array<double, 3> right{ -forward[2] * length / flat, 0, forward[0] * length / flat };
        const std::array<double, 3> up{ right[1] * forward[2] - right[2] * forward[1], right[2] * forward[0] - right[0] * forward[2],
                                        right[0] * forward[1] - right[1] * forward[0] };
        const auto along = [&](const std::array<double, 3>& way) { return offset[0] * way[0] + offset[1] * way[1] + offset[2] * way[2]; };
        const double depth = along(forward);
        const double reach = 1 / std::tan(camera_fov() * 3.14159265358979323846 / 360);
        const double ahead = depth > 0 ? depth : 1;
        return OnScreen{ (0.5 + 0.5 * along(right) / ahead * reach / aspect) * draw::screen_width,
                         (0.5 - 0.5 * along(up) / ahead * reach) * draw::screen_height, depth };
    }

    int l_world_to_screen(lua_State* L) {
        static const char* const axes[] = { "x", "y", "z" };
        std::array<double, 3> place{};
        for (size_t axis = 0; axis < 3; axis++) {
            lua_getfield(L, 1, axes[axis]);
            place.at(axis) = lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
        const std::optional<OnScreen> seen = to_screen(place);
        if (!seen.has_value()) {
            lua_pushboolean(L, 0);
            return 1;
        }
        const double unit = hud_unit();
        lua_pushnumber(L, seen->x / unit);
        lua_setfield(L, 2, "x");
        lua_pushnumber(L, seen->y / unit);
        lua_setfield(L, 2, "y");
        lua_pushnumber(L, -seen->depth);
        lua_setfield(L, 2, "z");
        lua_pushboolean(L, seen->depth > 0);
        return 1;
    }

    // What was drawn since the last call is put into the frame the game is building: its list is given a call of
    // this program's (lua_draw.h), if the game's pool has room for the one command.
    void call_drawn_list() {
        constexpr uint32_t call_list = 0x06000000; // gSPDisplayList
        constexpr uint32_t room_kept = 0x100;
        const uint32_t list = draw::finish_list();
        const uint32_t head = read_u32(display_list_head);
        if (list == 0 || head == 0 || head + room_kept > read_u32(gfx_pool_end)) {
            return;
        }
        write_u32(head, call_list);
        write_u32(head + 4, list);
        write_u32(display_list_head, head + 8);
    }

    int l_hud_hide(lua_State* /*L*/) {
        hud_hidden = true;
        return 0;
    }

    int l_hud_show(lua_State* /*L*/) {
        hud_hidden = false;
        return 0;
    }

    int l_hud_is_hidden(lua_State* L) {
        lua_pushboolean(L, hud_hidden);
        return 1;
    }

    int l_get_dialog_id(lua_State* L) {
        lua_pushinteger(L, static_cast<int16_t>(read_u16(dialog_id)));
        return 1;
    }

    int l_get_current_fov(lua_State* L) {
        lua_pushnumber(L, read_f32(fov_state + 4));
        return 1;
    }

    int l_get_current_object(lua_State* L) {
        push_struct(L, type_object, read_u32(current_object));
        return 1;
    }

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
    // than the one at the index changes nothing.
    int l_update_mod_menu(lua_State* L) {
        enum What : lua_Integer { Name, Checkbox, Slider, Inputbox };
        overlay::Element* element = overlay::find(static_cast<int>(to_integer(L, 1)));
        if (element == nullptr) {
            return 0;
        }
        const lua_Integer what = lua_tointeger(L, lua_upvalueindex(1));
        if (what == Name && lua_isstring(L, 2) != 0) {
            element->name = lua_tostring(L, 2);
        } else if (what == Checkbox && element->kind == overlay::Kind::Checkbox) {
            element->checked = lua_toboolean(L, 2) != 0;
        } else if (what == Slider && element->kind == overlay::Kind::Slider) {
            element->value = std::clamp(lua_tonumber(L, 2), element->low, element->high);
        } else if (what == Inputbox && element->kind == overlay::Kind::Inputbox && lua_isstring(L, 2) != 0) {
            element->text = lua_tostring(L, 2);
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
            lua_pushinteger(L, static_cast<int16_t>(index == 0 ? read_u16(curr_level) : slot != 0 ? read_u16(slot + slot_level) : 0));
        } else if (std::strcmp(key, "currAreaIndex") == 0) {
            const uint32_t slot = player_slot(index);
            lua_pushinteger(L, index == 0 ? static_cast<int16_t>(read_u16(curr_area_index)) : slot != 0 ? read_u8(slot + slot_area) : 0);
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

    // --- The sync tables (lua_net.h keeps their values; the prelude makes each mod's tables) ---

    // What _b3313_sync_get gives for a field that is a table, for the prelude to make a table of the mod's for.
    const char sync_table_mark = 0;
    // The hooks on the sync tables' fields: by mod, then by lua_net's hook key, a table of `tag` and `func`.
    constexpr const char* sync_hooks_key = "b3313.sync_hooks";
    // The prelude's _b3313_make_sync, by its reference in the registry.
    int make_sync = LUA_NOREF;

    // A key of a sync table as Lua gives it: a string, or a number that is an integer.
    bool to_net_key(lua_State* L, int index, net::Key& key) {
        if (lua_type(L, index) == LUA_TSTRING) {
            size_t length = 0;
            const char* text = lua_tolstring(L, index, &length);
            key = { true, 0, std::string(text, length) };
            return true;
        }
        int is_integer = 0;
        const lua_Integer integer = lua_type(L, index) == LUA_TNUMBER ? lua_tointegerx(L, index, &is_integer) : 0;
        key = { false, integer, {} };
        return is_integer != 0;
    }

    void push_net_key(lua_State* L, const net::Key& key) {
        if (key.is_text) {
            lua_pushlstring(L, key.text.data(), key.text.size());
        } else {
            lua_pushinteger(L, key.integer);
        }
    }

    // The path the prelude keeps for a sync table (an array of keys), and the key at `key_index` after it, if not 0.
    bool to_net_path(lua_State* L, int index, int key_index, net::Path& path) {
        if (!lua_istable(L, index)) {
            return false;
        }
        const auto count = static_cast<lua_Integer>(lua_rawlen(L, index));
        for (lua_Integer i = 1; i <= count; i++) {
            lua_rawgeti(L, index, i);
            net::Key key;
            const bool good = to_net_key(L, -1, key);
            lua_pop(L, 1);
            if (!good) {
                return false;
            }
            path.push_back(std::move(key));
        }
        net::Key key;
        if (key_index != 0 && !to_net_key(L, key_index, key)) {
            return false;
        }
        if (key_index != 0) {
            path.push_back(std::move(key));
        }
        return true;
    }

    void push_net_value(lua_State* L, const net::Value& value) {
        switch (value.kind) {
        case net::ValueKind::Nil: lua_pushnil(L); break;
        case net::ValueKind::False: lua_pushboolean(L, 0); break;
        case net::ValueKind::True: lua_pushboolean(L, 1); break;
        case net::ValueKind::Integer: lua_pushinteger(L, value.integer); break;
        case net::ValueKind::Float: lua_pushnumber(L, value.number); break;
        case net::ValueKind::Text: lua_pushlstring(L, value.text.data(), value.text.size()); break;
        case net::ValueKind::Table: lua_pushlightuserdata(L, const_cast<char*>(&sync_table_mark)); break;
        }
    }

    // _b3313_sync_get(mod, which, path, key): the field's value, the mark for a table.
    int l_sync_get(lua_State* L) {
        net::Path path;
        const net::Value* value = to_net_path(L, 3, 4, path)
                                      ? net::get(static_cast<size_t>(lua_tointeger(L, 1)), static_cast<int>(lua_tointeger(L, 2)), path)
                                      : nullptr;
        if (value == nullptr) {
            lua_pushnil(L);
        } else {
            push_net_value(L, *value);
        }
        return 1;
    }

    // _b3313_sync_set(mod, which, path, key, value): whether the field changed, and what it held. A refusal is said
    // in the log at the line of the mod's that wrote it, which called the prelude's function that called this.
    // A nil, boolean, number or string as the sessions' tables and messages hold it; false for any other.
    bool to_net_scalar(lua_State* L, int index, net::Value& value) {
        value = {};
        switch (lua_type(L, index)) {
        case LUA_TNIL: return true;
        case LUA_TBOOLEAN:
            value.kind = lua_toboolean(L, index) != 0 ? net::ValueKind::True : net::ValueKind::False;
            return true;
        case LUA_TNUMBER:
            if (lua_isinteger(L, index) != 0) {
                value.kind = net::ValueKind::Integer;
                value.integer = lua_tointeger(L, index);
            } else {
                value.kind = net::ValueKind::Float;
                value.number = lua_tonumber(L, index);
            }
            return true;
        case LUA_TSTRING: {
            size_t length = 0;
            const char* text = lua_tolstring(L, index, &length);
            value.kind = net::ValueKind::Text;
            value.text.assign(text, length);
            return true;
        }
        default: return false;
        }
    }

    int l_sync_set(lua_State* L) {
        net::Path path;
        net::Value value;
        bool good = to_net_path(L, 3, 4, path);
        switch (lua_type(L, 5)) {
        case LUA_TNIL:
        case LUA_TBOOLEAN:
        case LUA_TNUMBER:
        case LUA_TSTRING: to_net_scalar(L, 5, value); break;
        case LUA_TTABLE:
            value.kind = net::ValueKind::Table;
            lua_pushnil(L);
            if (lua_next(L, 5) != 0) {
                lua_pop(L, 2);
                good = false; // only an empty table is taken, as it is made a sync table in turn
            }
            break;
        default: good = false;
        }
        const auto refused = [L](const std::string& why) {
            luaL_where(L, 2);
            const std::string at = lua_tostring(L, -1);
            lua_pop(L, 1);
            // A key's text without its metamethods, which are a mod's code and may fail.
            const int type = lua_type(L, 4);
            std::string key = std::string{ "a " } + lua_typename(L, type) + " key";
            if (type == LUA_TSTRING || type == LUA_TNUMBER) {
                lua_pushvalue(L, 4); // a copy, as lua_tostring turns a number into a string where it lies
                key = lua_tostring(L, -1);
                lua_pop(L, 1);
            }
            complain(at + why + ": " + key + " was not set");
        };
        if (!good) {
            refused("a sync table takes numbers, booleans, strings and empty tables, by keys that are strings or integers");
            lua_pushboolean(L, 0);
            return 1;
        }
        net::Value old;
        std::string why;
        const net::Wrote wrote =
            net::set(static_cast<size_t>(lua_tointeger(L, 1)), static_cast<int>(lua_tointeger(L, 2)), path, value, old, why);
        if (wrote == net::Wrote::Full) {
            // Said once for the place, whichever key: the room is the mod's, not the field's.
            luaL_where(L, 2);
            complain(std::string{ lua_tostring(L, -1) } + why + ": what is written there past it is not set");
            lua_pop(L, 1);
        } else if (wrote == net::Wrote::Refused && !why.empty()) {
            refused(why);
        }
        lua_pushboolean(L, wrote == net::Wrote::Changed ? 1 : 0);
        push_net_value(L, old);
        return 2;
    }

    // _b3313_sync_keys(mod, which, path): the keys of that table, as an array.
    int l_sync_keys(lua_State* L) {
        net::Path path;
        lua_newtable(L);
        if (to_net_path(L, 3, 0, path)) {
            lua_Integer at = 1;
            for (const net::Key& key : net::keys(static_cast<size_t>(lua_tointeger(L, 1)), static_cast<int>(lua_tointeger(L, 2)), path)) {
                push_net_key(L, key);
                lua_rawseti(L, -2, at++);
            }
        }
        return 1;
    }

    // _b3313_sync_hook_key(which, path, key): the hook key of that field; for a key no table takes, one no field has.
    int l_sync_hook_key(lua_State* L) {
        net::Path path;
        if (to_net_path(L, 2, 3, path)) {
            const std::string key = net::hook_key(static_cast<int>(lua_tointeger(L, 1)), path);
            lua_pushlstring(L, key.data(), key.size());
        } else {
            lua_pushliteral(L, "none");
        }
        return 1;
    }

    // network_is_server(): whether this game is sm64coopdx's server for the mod that asks.
    int l_network_is_server(lua_State* L) {
        lua_pushboolean(L, net::is_authority(innermost_mod(L, 1)) ? 1 : 0);
        return 1;
    }

    // network_send(reliable, table) and network_send_to(index, reliable, table) from `first`: the table's strings,
    // numbers and booleans, to the other games running the mod that asks (net::send), as HOOK_ON_PACKET_RECEIVE's
    // table there. Alone, or while joining, it goes nowhere, as in sm64coopdx alone.
    int send_message(lua_State* L, std::optional<int> to, int first) {
        const bool reliable = lua_toboolean(L, first) != 0;
        luaL_checktype(L, first + 1, LUA_TTABLE);
        const auto refused = [L](const std::string& why) {
            luaL_where(L, 1);
            complain(std::string{ lua_tostring(L, -1) } + why + ": the message was not sent");
            lua_pop(L, 1);
        };
        net::Entries entries;
        lua_pushnil(L);
        while (lua_next(L, first + 1) != 0) {
            net::Key key;
            net::Value value;
            if (!to_net_key(L, -2, key) || !to_net_scalar(L, -1, value)) {
                lua_pop(L, 2);
                refused("a message takes strings, numbers and booleans, by keys that are strings or integers");
                return 0;
            }
            entries.emplace_back(std::move(key), std::move(value));
            lua_pop(L, 1);
        }
        std::string why;
        if (!net::send(innermost_mod(L, 1), to, reliable, entries, why) && !why.empty()) {
            refused(why);
        }
        return 0;
    }

    int l_network_send(lua_State* L) {
        return send_message(L, std::nullopt, 1);
    }

    int l_network_send_to(lua_State* L) {
        return send_message(L, static_cast<int>(luaL_checkinteger(L, 1)), 2);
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
            lua_rawseti(L, -2, i);
        }
        lua_setglobal(L, "gNetworkPlayers");

        // What the prelude makes each mod's sync tables with (lua_net.h keeps their values).
        lua_pushlightuserdata(L, const_cast<char*>(&sync_table_mark));
        lua_setglobal(L, "_b3313_sync_table_mark");
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, sync_hooks_key);
        lua_setglobal(L, "_b3313_sync_hooks");

        // Kept by each game for itself: nothing here is sent to another player yet.
        for (const char* name : { "gLevelValues", "gBehaviorValues", "gServerSettings", "gNametagsSettings" }) {
            lua_newtable(L);
            lua_setglobal(L, name);
        }
        push_struct(L, type_lakitu, lakitu_state);
        lua_setglobal(L, "gLakituState");
        push_struct(L, type_vec3f, global_sound_source);
        lua_setglobal(L, "gGlobalSoundSource");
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
-- The game's own HUD pictures, by the table of them each is in (the HUD's, the camera's) and its place there.
gTextures = {}
for name, at in pairs({ coin = { 0, 51 }, mario_head = { 0, 52 }, star = { 0, 53 }, apostrophe = { 0, 56 },
    double_quote = { 0, 57 }, camera = { 1, 0 }, lakitu = { 1, 2 }, no_camera = { 1, 3 }, arrow_up = { 1, 4, 8 },
    arrow_down = { 1, 5, 8 } }) do
    gTextures[name] = { name = name, width = at[3] or 16, height = at[3] or 16, _table = at[1], _index = at[2] }
end
for _, name in ipairs({ 'luigi_head', 'toad_head', 'waluigi_head', 'wario_head' }) do
    gTextures[name] = gTextures.mario_head
end
gVec3fZero = { x = 0, y = 0, z = 0 }
gVec3fOne = { x = 1, y = 1, z = 1 }
gVec3sZero = { x = 0, y = 0, z = 0 }
RESOLUTION_DJUI, RESOLUTION_N64 = 0, 1
FONT_NORMAL, FONT_MENU, FONT_HUD, FONT_ALIASED, FONT_CUSTOM_HUD, FONT_RECOLOR_HUD, FONT_SPECIAL = 0, 1, 2, 3, 4, 5, 6
FONT_LEGACY, FONT_TINY, FONT_COUNT = -1, -1, 7
TEXT_HALIGN_LEFT, TEXT_HALIGN_CENTER, TEXT_HALIGN_RIGHT = 0, 0.5, 1
TEXT_VALIGN_TOP, TEXT_VALIGN_CENTER, TEXT_VALIGN_BOTTOM = 0, 0.5, 1

-- The sync tables, sm64coopdx's: each mod has its own gGlobalSyncTable and gPlayerSyncTable, made as the mod loads
-- (_b3313_make_sync). A field takes a number, a boolean, a string, nil or an empty table (which is a sync table in
-- turn), and the function hooked to a field is called with its tag, the old value and the new when the field is given
-- another value. The values are kept in lua_net.cpp, where a session shares them: a table here is only a mod's place
-- in them, which is why a table kept from a sync table goes on showing what is there now.
do
    local call_reported = _b3313_call_reported
    local get, set, keys, hook_key = _b3313_sync_get, _b3313_sync_set, _b3313_sync_keys, _b3313_sync_hook_key
    local TABLE, hooks = _b3313_sync_table_mark, _b3313_sync_hooks
    _b3313_call_reported, _b3313_sync_get, _b3313_sync_set, _b3313_sync_keys, _b3313_sync_hook_key = nil, nil, nil, nil, nil
    _b3313_sync_table_mark, _b3313_sync_hooks = nil, nil
    local places = setmetatable({}, { __mode = 'k' }) -- each table to its mod, `which`, path and the tables in it
    local make
    local function shown(proxy, key, value)
        if value ~= TABLE then return value end
        -- The same table each time while a mod keeps it, as sm64coopdx's are.
        local place = places[proxy]
        local kept = place.inner[key]
        if kept then return kept end
        local path = { table.unpack(place.path) }
        path[#path + 1] = key
        kept = make(place.mod, place.which, path)
        place.inner[key] = kept
        return kept
    end
    local meta = {
        __index = function(proxy, key)
            local place = places[proxy]
            return shown(proxy, key, get(place.mod, place.which, place.path, key))
        end,
        __newindex = function(proxy, key, value)
            local place = places[proxy]
            local changed, old = set(place.mod, place.which, place.path, key, value)
            if not changed then return end
            local mine = hooks[place.mod]
            local hook = mine and mine[hook_key(place.which, place.path, key)]
            if hook then call_reported(hook.func, hook.tag, shown(proxy, key, old), proxy[key]) end
        end,
        __pairs = function(proxy)
            local place, fields = places[proxy], {}
            for _, key in ipairs(keys(place.mod, place.which, place.path)) do fields[key] = proxy[key] end
            return next, fields, nil
        end,
        __metatable = false,
    }
    make = function(mod, which, path)
        local proxy = setmetatable({}, meta)
        places[proxy] = { mod = mod, which = which, path = path, inner = setmetatable({}, { __mode = 'v' }) }
        return proxy
    end
    function _b3313_make_sync(mod)
        local players = {}
        for i = 0, MAX_PLAYERS - 1 do players[i] = make(mod, i, {}) end
        local player_tables = setmetatable({}, {
            __index = players,
            __newindex = function() error('gPlayerSyncTable is read-only: set the fields of its tables', 2) end,
            __pairs = function() return next, players, nil end,
            __metatable = false,
        })
        return make(mod, -1, {}), player_tables
    end
    function hook_on_sync_table_change(sync, field, tag, func)
        local place = places[sync]
        if place == nil or type(func) ~= 'function' then
            log_to_console('hook_on_sync_table_change takes a sync table, a field, a tag and a function')
            return
        end
        hooks[place.mod] = hooks[place.mod] or {}
        hooks[place.mod][hook_key(place.which, place.path, field)] = { tag = tag, func = func }
    end
end
ACTION_HOOK_EVERY_FRAME, ACTION_HOOK_GRAVITY = 0, 1
ACT_FLAG_CUSTOM_ACTION = 0x40000000
HAZARD_TYPE_LAVA_FLOOR, HAZARD_TYPE_LAVA_WALL, HAZARD_TYPE_QUICKSAND = 1, 2, 3
HAZARD_TYPE_HORIZONTAL_WIND, HAZARD_TYPE_VERTICAL_WIND = 4, 5

-- sm64coopdx's own helpers that are arithmetic on what a mod already has.
local function whole(x) return math.tointeger(x) or (x >= 0 and math.floor(x) or math.ceil(x)) end
local function same(x) return x end
local shared = { 'zero', 'dist', 'hdist', 'length', 'dot', 'mul', 'mult', 'div', 'dif', 'prod', 'combine', 'is_zero',
    'set_magnitude' }
local own = {
    f = { 'project', 'to_vec3i' },
    s = { 'cross', 'normalize', 'to_vec3i' },
    i = { 'set', 'copy', 'add', 'sub', 'sum', 'cross', 'normalize', 'to_vec3f', 'to_vec3s' },
}
for kind, extra in pairs(own) do
    local fix = kind == 'f' and same or whole
    local function put(d, x, y, z) d.x, d.y, d.z = fix(x), fix(y), fix(z) return d end
    local v = {}
    function v.zero(d) return put(d, 0, 0, 0) end
    function v.dist(a, b) return math.sqrt((a.x - b.x) ^ 2 + (a.y - b.y) ^ 2 + (a.z - b.z) ^ 2) end
    function v.hdist(a, b) return math.sqrt((a.x - b.x) ^ 2 + (a.z - b.z) ^ 2) end
    function v.length(a) return math.sqrt(a.x ^ 2 + a.y ^ 2 + a.z ^ 2) end
    function v.dot(a, b) return a.x * b.x + a.y * b.y + a.z * b.z end
    function v.mul(d, a) return put(d, d.x * a, d.y * a, d.z * a) end
    function v.mult(d, a) return put(d, d.x * a.x, d.y * a.y, d.z * a.z) end
    function v.div(d, a) if a == 0 then return d end return put(d, d.x / a, d.y / a, d.z / a) end
    function v.dif(d, a, b) return put(d, a.x - b.x, a.y - b.y, a.z - b.z) end
    function v.prod(d, a, b) return put(d, a.x * b.x, a.y * b.y, a.z * b.z) end
    function v.combine(d, a, b, sa, sb) return put(d, a.x * sa + b.x * sb, a.y * sa + b.y * sb, a.z * sa + b.z * sb) end
    function v.is_zero(a) return a.x == 0 and a.y == 0 and a.z == 0 end
    function v.set_magnitude(d, mag)
        local length = v.length(d)
        if length == 0 then return d end
        return put(d, d.x * mag / length, d.y * mag / length, d.z * mag / length)
    end
    function v.normalize(d) return v.set_magnitude(d, 1) end
    function v.project(d, a, onto)
        local over = v.dot(onto, onto)
        if over == 0 then return put(d, 0, 0, 0) end
        local by = v.dot(a, onto) / over
        return put(d, onto.x * by, onto.y * by, onto.z * by)
    end
    function v.cross(d, a, b) return put(d, a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x) end
    function v.set(d, x, y, z) return put(d, x, y, z) end
    function v.copy(d, a) return put(d, a.x, a.y, a.z) end
    function v.add(d, a) return put(d, d.x + a.x, d.y + a.y, d.z + a.z) end
    function v.sub(d, a) return put(d, d.x - a.x, d.y - a.y, d.z - a.z) end
    function v.sum(d, a, b) return put(d, a.x + b.x, a.y + b.y, a.z + b.z) end
    function v.to_vec3f(d, a) d.x, d.y, d.z = a.x, a.y, a.z return d end
    function v.to_vec3i(d, a) d.x, d.y, d.z = whole(a.x), whole(a.y), whole(a.z) return d end
    v.to_vec3s = v.to_vec3i
    for _, names in ipairs({ shared, extra }) do
        for _, name in ipairs(names) do rawset(_G, 'vec3' .. kind .. '_' .. name, v[name]) end
    end
end
function degrees_to_sm64(degrees) return math.s16(degrees * 0x10000 / 360) end
function radians_to_sm64(radians) return math.s16(radians * 0x8000 / math.pi) end
function sm64_to_degrees(angle) return angle * 360 / 0x10000 end
function sm64_to_radians(angle) return angle * math.pi / 0x8000 end
function smooth_step(edge0, edge1, x)
    local t = math.clamp((x - edge0) / (edge1 - edge0), 0, 1)
    return t * t * (3 - 2 * t)
end
absf_2 = math.abs
function get_uncolored_string(text) return (text:gsub('\\#%x+\\', '')) end
function obj_set_vel(o, x, y, z) o.oVelX, o.oVelY, o.oVelZ = x, y, z end
function obj_set_gfx_pos(o, x, y, z) local p = o.header.gfx.pos p.x, p.y, p.z = x, y, z end
function obj_set_gfx_scale(o, x, y, z) local s = o.header.gfx.scale s.x, s.y, s.z = x, y, z end
function obj_set_gfx_angle(o, pitch, yaw, roll) local a = o.header.gfx.angle a.x, a.y, a.z = pitch, yaw, roll end
function obj_set_move_angle(o, pitch, yaw, roll) o.oMoveAnglePitch, o.oMoveAngleYaw, o.oMoveAngleRoll = pitch, yaw, roll end
function obj_set_face_angle(o, pitch, yaw, roll) o.oFaceAnglePitch, o.oFaceAngleYaw, o.oFaceAngleRoll = pitch, yaw, roll end
function obj_set_hitbox_radius_and_height(o, radius, height) o.hitboxRadius, o.hitboxHeight = radius, height end
function obj_set_hurtbox_radius_and_height(o, radius, height) o.hurtboxRadius, o.hurtboxHeight = radius, height end
function obj_is_coin(o) return o.oInteractType == INTERACT_COIN end
function get_mario_state_from_object(o)
    for i = 0, MAX_PLAYERS - 1 do
        if gMarioStates[i].marioObj == o then return gMarioStates[i] end
    end
    return nil
end
function is_player_in_local_area(m) return is_player_active(m) end
function network_player_from_global_index(index) return gNetworkPlayers[index] end
function course_is_main_course(course) return course >= 1 and course <= 15 end
function mario_is_crouching(m)
    local a = m.action
    return a == ACT_START_CROUCHING or a == ACT_CROUCHING or a == ACT_STOP_CROUCHING or a == ACT_START_CRAWLING
        or a == ACT_CRAWLING or a == ACT_STOP_CRAWLING or a == ACT_CROUCH_SLIDE
end
)lua";

    void register_functions(lua_State* L) {
        static const luaL_Reg functions[] = {
            { "hook_event", l_hook_event },
            { "define_custom_obj_fields", l_define_custom_obj_fields },
            { "djui_chat_message_create", l_chat_message },
            { "djui_popup_create", l_popup },
            { "log_to_console", l_log },
            { "print", l_print },
            { "network_is_server", l_network_is_server },
            { "network_send", l_network_send },
            { "network_send_to", l_network_send_to },
            { "network_is_moderator", l_true },
            { "network_local_index_from_global", l_same_index },
            { "network_global_index_from_local", l_same_index },
            { "network_player_connected_count", l_connected_count },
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
            { "djui_hud_print_text_interpolated", l_print_text_interpolated },
            { "djui_hud_print_outlined_text", l_print_outlined_text },
            { "djui_hud_render_rect", l_render_rect },
            { "djui_hud_render_rect_interpolated", l_render_rect_interpolated },
            { "djui_hud_render_texture", l_render_texture },
            { "djui_hud_render_texture_interpolated", l_render_texture_interpolated },
            { "djui_hud_world_pos_to_screen_pos", l_world_to_screen },
            { "djui_hud_set_resolution", l_set_resolution },
            { "djui_hud_get_resolution", l_get_resolution },
            { "djui_hud_set_font", l_set_font },
            { "djui_hud_get_font", l_get_font },
            { "djui_hud_set_color", l_set_color },
            { "djui_hud_set_adjusted_color", l_set_color },
            { "djui_hud_get_color", l_get_color },
            { "djui_hud_reset_color", l_reset_color },
            { "djui_hud_set_rotation", l_nothing },
            { "djui_hud_set_text_alignment", l_set_text_alignment },
            { "_b3313_call_reported", l_call_reported },
            { "_b3313_sync_get", l_sync_get },
            { "_b3313_sync_set", l_sync_set },
            { "_b3313_sync_keys", l_sync_keys },
            { "_b3313_sync_hook_key", l_sync_hook_key },
            { "djui_hud_set_rotation_interpolated", l_nothing },
            { "djui_hud_is_pause_menu_created", l_false },
            { "network_player_set_description", l_nothing },
            { "hud_hide", l_hud_hide },
            { "hud_show", l_hud_show },
            { "hud_is_hidden", l_hud_is_hidden },
            { "get_dialog_id", l_get_dialog_id },
            { "get_current_fov", l_get_current_fov },
            { "get_current_object", l_get_current_object },
            { "get_network_area_timer", l_get_global_timer },
            { "hook_chat_command", l_hook_chat_command },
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
            { "get_active_mod", l_get_active_mod },
            { "get_mod_files", l_get_mod_files },
            { nullptr, nullptr },
        };
        lua_pushglobaltable(L);
        luaL_setfuncs(L, functions, 0);
        // What a mod may call and nothing here acts on yet: registering is taken, and said once.
        for (const char* name : { "network_init_object", "network_send_object",
                                  "audio_sample_play", "audio_stream_play", "rom_hack_cam_set_collisions",
                                  "camera_set_use_course_specific_settings" }) {
            lua_pushstring(L, name);
            lua_pushcclosure(L, l_not_yet, 1);
            lua_setfield(L, -2, name);
        }
        // The four that change a mod menu's element, each of which knows which it is.
        lua_Integer which = 0;
        for (const char* name : { "update_mod_menu_element_name", "update_mod_menu_element_checkbox",
                                  "update_mod_menu_element_slider", "update_mod_menu_element_inputbox" }) {
            lua_pushinteger(L, which++);
            lua_pushcclosure(L, l_update_mod_menu, 1);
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

    // The mods that run, in the order they load. A mod's number here is what this layer knows it by: each function a
    // mod made is its mod's, by the chunk it was made in, and so is each block of Lua's memory made while one of its
    // functions ran. Number 0 is this layer itself (its prelude, the functions it gives in C).
    struct LoadedMod {
        modlist::Mod info;
        bool stopped = false;
    };
    std::vector<LoadedMod> loaded(1);
    std::map<std::string, size_t> loaded_by_id;

    // A mod's saved values: in lua-storage, or for a server's mod in lua-storage/server, so that it and the player's
    // own mod of the same id never read each other's.
    std::filesystem::path storage_file(const std::string& mod) {
        const auto found = loaded_by_id.find(mod);
        const bool from_server = found != loaded_by_id.end() && modlist::from_server(loaded[found->second].info);
        return (from_server ? storage_folder / "server" : storage_folder) / (mod + ".sav");
    }

    // The mod whose file a chunk's name is: a mod's file is the chunk "<the mod's id>/<the file's path in the mod>",
    // or "<its file>" for a mod of one file, and Lua begins a fault's text with it. So a fault names its mod, and no
    // path on this PC. 0 for a chunk of no mod's.
    size_t mod_of_chunk(std::string_view chunk) {
        const std::string_view first = chunk.substr(0, chunk.find_first_of("/:"));
        for (const std::string_view id : { first, first.ends_with(".lua") ? first.substr(0, first.size() - 4) : std::string_view{} }) {
            if (const auto found = loaded_by_id.find(std::string{ id }); !id.empty() && found != loaded_by_id.end()) {
                return found->second;
            }
        }
        return 0;
    }

    // The mod of the innermost function of a mod on L's stack, from `level` (0 the function running) outward, or 0:
    // the mod whose code is running, through this layer's own functions and Lua's.
    size_t innermost_mod(lua_State* L, int level) {
        lua_Debug info{};
        for (; lua_getstack(L, level, &info) != 0; level++) {
            if (lua_getinfo(L, "S", &info) != 0 && info.source[0] == '@') {
                if (const size_t mod = mod_of_chunk(info.source + 1); mod != 0) {
                    return mod;
                }
            }
        }
        return 0;
    }

    // What each mod that runs uses that is not here, in the order it was first used, as the list shows it. What a
    // mod's files are is known before it runs (choose_mods); what it calls and hooks is added as it does.
    std::vector<std::vector<std::string>> missing(1);

    void add_missing(size_t mod, const std::string& what) {
        if (mod == 0 || mod >= missing.size() || std::find(missing[mod].begin(), missing[mod].end(), what) != missing[mod].end()) {
            return;
        }
        missing[mod].push_back(what);
        overlay::set_mod_missing(loaded.at(mod).info.id, missing[mod]);
    }

    void note_missing(lua_State* L, const std::string& what) {
        add_missing(innermost_mod(L, 1), what);
    }

    // The mod a fault is of: the mod whose code was running when it was raised. The message handler of each call into
    // the mods finds it on the stack, before Lua unwinds it.
    size_t fault_mod = 0;

    int traceback(lua_State* L) {
        fault_mod = innermost_mod(L, 1);
        if (lua_isstring(L, 1) == 0) {
            // error() may be given any value: one that is no text is named by its type.
            lua_pushfstring(L, "an error that is a %s, not text", luaL_typename(L, 1));
            lua_replace(L, 1);
        }
        luaL_traceback(L, L, lua_tostring(L, 1), 1);
        return 1;
    }

    // The mod a function is: by the chunk it was made in, found once and then kept beside it.
    constexpr const char* owners_key = "b3313.owners"; // a weak table: a function to its mod's number
    size_t owner_of(lua_State* L, int index) {
        if (lua_type(L, index) != LUA_TFUNCTION) {
            return 0;
        }
        index = lua_absindex(L, index);
        lua_getfield(L, LUA_REGISTRYINDEX, owners_key);
        lua_pushvalue(L, index);
        if (lua_rawget(L, -2) == LUA_TNUMBER) {
            const auto owner = static_cast<size_t>(lua_tointeger(L, -1));
            lua_pop(L, 2);
            return owner;
        }
        lua_pop(L, 1);
        size_t owner = 0;
        lua_Debug info{};
        lua_pushvalue(L, index);
        if (lua_getinfo(L, ">S", &info) != 0 && info.source != nullptr && info.source[0] == '@') {
            owner = mod_of_chunk(info.source + 1);
        }
        lua_pushvalue(L, index);
        lua_pushinteger(L, static_cast<lua_Integer>(owner));
        lua_rawset(L, -3);
        lua_pop(L, 1);
        return owner;
    }

    // A mod's script failed: its fault goes to the log, named by its mod, once for each text, and the notice
    // sm64coopdx gives of the mod is shown each time. `what` is what the call was for (an event, a file, a command).
    void report_fault(const char* what, size_t mod, const std::string& fault) {
        if (mod == 0) {
            complain(std::string{ what } + ": " + fault, true);
            return;
        }
        const std::string& name = loaded.at(mod).info.name;
        complain(name + " (" + what + "): " + fault, true);
        overlay::fault(name);
    }

    // A mod stopped runs no more of its functions until the game starts again: not its hooks, behaviors, actions,
    // commands nor its menu's functions. The list says so, and why.
    void stop_mod(size_t mod, const std::string& why) {
        if (mod == 0 || mod >= loaded.size() || loaded[mod].stopped) {
            return;
        }
        loaded[mod].stopped = true;
        const std::string& name = loaded[mod].info.name;
        say(name + " was stopped: " + why + ". It runs again when the game starts again.", true);
        overlay::stopped(name);
        overlay::set_mod_status(loaded[mod].info.id, "stopped", "Stopped: " + why + ".");
    }

    // A mod's function that never ends would hold the game still for good, which sm64coopdx lets happen. Here Lua
    // looks at the clock every so many instructions, and once a call into the mods has run for five seconds, the
    // mod whose code was running is stopped, and with it the mod whose call it was, if another. Lua's count hook runs
    // in the thread it was set in and in the coroutines made from it, never inside a C function (the pattern matcher
    // has a check of its own for that, pattern_check) and never in a finalizer (which mods are given none of, as
    // l_setmetatable says).
    constexpr int watch_every = 1'000'000;
    constexpr std::chrono::seconds longest_call{ 5 };
    int calls_deep = 0;
    std::chrono::steady_clock::time_point call_began;
    size_t running = 0; // the mod whose function this layer called last, of the calls still running
    // Set once the time is up, until the outermost call has ended: from then every instruction raises the error, so
    // that no pcall or coroutine of a mod's own can catch it and run on.
    bool stopping = false;
    size_t ran_too_long = 0; // the mod whose code was running when the time was up

    void watch(lua_State* L, lua_Debug* info);

    bool past_time() {
        return calls_deep > 0 && (stopping || std::chrono::steady_clock::now() - call_began > longest_call);
    }

    [[noreturn]] void halt(lua_State* L, size_t culprit) {
        if (!stopping) {
            stopping = true;
            ran_too_long = culprit != 0 ? culprit : running;
        }
        // In the thread running and in the main one, which a coroutine's error returns to.
        lua_sethook(L, watch, LUA_MASKCOUNT, 1);
        lua_sethook(state, watch, LUA_MASKCOUNT, 1);
        luaL_error(L, "ran for more than five seconds, so its mod was stopped");
        std::abort(); // luaL_error does not return
    }

    // The mod of the function running at `level` of L's stack (0 the running one), or 0.
    size_t mod_at(lua_State* L, int level, lua_Debug* info) {
        if ((level >= 0 && lua_getstack(L, level, info) == 0) || lua_getinfo(L, "S", info) == 0 || info->source[0] != '@') {
            return 0;
        }
        return mod_of_chunk(info->source + 1);
    }

    void watch(lua_State* L, lua_Debug* info) {
        if (!past_time()) {
            // A coroutine that ran when the time of a call before was up goes back to being looked at seldom.
            if (lua_gethookcount(L) != watch_every) {
                lua_sethook(L, watch, LUA_MASKCOUNT, watch_every);
            }
            return;
        }
        halt(L, stopping ? 0 : mod_at(L, -1, info));
    }

    // Lua's pattern matcher calls this every so many steps (the one change to Lua, in third_party/lua's lstrlib.c),
    // where no hook can run: the mod running is the one whose function called the string function.
    void pattern_check(lua_State* L) {
        if (past_time()) {
            lua_Debug info{};
            halt(L, stopping ? 0 : mod_at(L, 1, &info));
        }
    }

    // --- Lua's memory ---

    // Lua is given its memory by this allocator, which keeps two things. Each block begins with the number of the mod
    // whose function was running when it was made, so what each mod holds is known (Luau keeps a memory category in
    // each object for the same end). And all mods together may hold at most `memory_budget`: past it, a block a
    // mod's call asks for is refused, which Lua makes a "not enough memory" fault of the call (after a full
    // collection and one more try). The budget holds only inside a mod's call: an allocation refused outside any
    // protected call would end the program.
    constexpr size_t memory_budget = size_t{ 512 } << 20;
    constexpr size_t block_head = 16; // the mod's number, in room that keeps the block aligned as malloc's are
    size_t memory_total = 0;
    std::vector<size_t> memory_held(1); // by mod number; as long as `loaded` before a mod runs
    bool memory_ran_out = false;
    size_t memory_refused_to = 0; // the mod whose call was refused a block last: a memory fault's mod

    void* allocate(void* /*unused*/, void* block, size_t old_size, size_t new_size) {
        uint8_t* const base = block != nullptr ? static_cast<uint8_t*>(block) - block_head : nullptr;
        if (block == nullptr) {
            old_size = 0; // Lua says then which kind of object it is making
        }
        auto owner = static_cast<uint32_t>(running);
        if (base != nullptr) {
            std::memcpy(&owner, base, sizeof owner);
        }
        if (new_size == 0) {
            std::free(base);
            memory_total -= old_size;
            memory_held[owner] -= old_size;
            return nullptr;
        }
        if (new_size > old_size && calls_deep > 0 && memory_total - old_size + new_size > memory_budget) {
            memory_ran_out = true;
            memory_refused_to = running;
            return nullptr;
        }
        void* moved = std::realloc(base, new_size + block_head);
        if (moved == nullptr) {
            if (new_size > old_size) {
                return nullptr;
            }
            moved = base; // a block made smaller is kept as it was: Lua takes for granted that it can be made so
        }
        std::memcpy(moved, &owner, sizeof owner);
        memory_total = memory_total - old_size + new_size;
        memory_held[owner] = memory_held[owner] - old_size + new_size;
        return static_cast<uint8_t*>(moved) + block_head;
    }

    std::string megabytes(size_t bytes) {
        return std::to_string((bytes + (size_t{ 1 } << 19)) >> 20) + " MB";
    }

    // What Lua's registry keeps of the mods: each one's globals by its id, and what each of its files gave when it
    // was run, by the chunk's name.
    constexpr const char* environments_key = "b3313.environments";
    constexpr const char* loaded_key = "b3313.loaded";
    constexpr char being_loaded = 0; // its address marks a file that is being run, or failed

    // A stopped mod's globals are emptied, so that what only they held can be collected.
    void let_go(lua_State* L, size_t mod) {
        lua_getfield(L, LUA_REGISTRYINDEX, environments_key);
        if (lua_getfield(L, -1, loaded.at(mod).info.id.c_str()) == LUA_TTABLE) {
            lua_pushnil(L);
            while (lua_next(L, -2) != 0) {
                lua_pop(L, 1);
                lua_pushvalue(L, -1);
                lua_pushnil(L);
                lua_rawset(L, -4); // a field set to nil while the table is gone through, which Lua allows
            }
        }
        lua_pop(L, 2);
    }

    // After the outermost call: the mods that ran too long are stopped; and if Lua's memory ran out and stays over
    // half the budget after a full collection, the mod holding the most is stopped and its globals let go, so that
    // the others have room again. sm64coopdx's mods hold a few megabytes: one holding hundreds is leaking. A request
    // too big to fit while little is held (a string of a gigabyte) fails its own call and stops nobody.
    void settle(size_t owner) {
        lua_State* L = state;
        if (stopping) {
            stopping = false;
            lua_sethook(L, watch, LUA_MASKCOUNT, watch_every);
            const size_t culprit = ran_too_long;
            ran_too_long = 0;
            if (culprit == 0 || culprit == owner) {
                stop_mod(owner, "a function of it ran for more than five seconds");
            } else {
                stop_mod(culprit, "a function of it ran for more than five seconds");
                stop_mod(owner, "it called a function of " + loaded.at(culprit).info.name +
                                    "'s that ran for more than five seconds");
            }
        }
        if (memory_ran_out) {
            memory_ran_out = false;
            lua_gc(L, LUA_GCCOLLECT, 0);
            if (memory_total > memory_budget / 2) {
                size_t biggest = 0;
                for (size_t mod = 1; mod < loaded.size(); mod++) {
                    if (!loaded[mod].stopped && memory_held.at(mod) > memory_held.at(biggest)) {
                        biggest = mod;
                    }
                }
                if (biggest != 0) {
                    stop_mod(biggest, "it held " + megabytes(memory_held[biggest]) + " of the " + megabytes(memory_budget) +
                                          " all mods may hold");
                    let_go(L, biggest);
                    lua_gc(L, LUA_GCCOLLECT, 0);
                }
            }
        }
    }

    // --- What each mod costs ---

    // The time each mod's functions ran, by mod number: in the frame going on, and over the frames of the second
    // going on, in all and in its slowest frame. A call charges the mod running until then up to its start, and its
    // own mod from there to its end, so that a mod's time leaves out what it called of other mods' (an event a game
    // function it called runs).
    using Clock = std::chrono::steady_clock;
    std::vector<Clock::duration> spent_this_frame(1);
    std::vector<Clock::duration> spent_this_second(1);
    std::vector<Clock::duration> slowest_this_second(1);
    Clock::time_point charged_until;
    int frames_this_second = 0;
    constexpr int frames_a_second = 30; // the game's

    // At each frame's start: the frame gone is added up, and once a second each mod's cost is shown in the list.
    void tally_frame() {
        for (size_t mod = 1; mod < loaded.size(); mod++) {
            spent_this_second[mod] += spent_this_frame[mod];
            slowest_this_second[mod] = std::max(slowest_this_second[mod], spent_this_frame[mod]);
            spent_this_frame[mod] = {};
        }
        if (++frames_this_second < frames_a_second) {
            return;
        }
        using Milliseconds = std::chrono::duration<double, std::milli>;
        for (size_t mod = 1; mod < loaded.size(); mod++) {
            overlay::set_mod_cost(loaded[mod].info.id, { Milliseconds{ spent_this_second[mod] }.count() / frames_a_second,
                                                         Milliseconds{ slowest_this_second[mod] }.count(), memory_held.at(mod) });
            spent_this_second[mod] = {};
            slowest_this_second[mod] = {};
        }
        frames_this_second = 0;
    }

    // What the call into the mods that is running was for (an event's name, a file's, a command's), which a crash is
    // told by (a2ae_lua::note_crash), and the thread the mods run on.
    const char* running_what = "";
    std::thread::id mods_thread;

    // Runs the function under the arguments on the stack's top, as lua_pcall does, and reports a fault. A function of
    // a stopped mod is not run, nor any while a call that ran too long is being ended.
    bool call(lua_State* L, int arguments, int results, const char* what) {
        const int function = lua_gettop(L) - arguments;
        const size_t owner = owner_of(L, function);
        if (stopping || loaded.at(owner).stopped) {
            lua_settop(L, function - 1);
            return false;
        }
        lua_pushcfunction(L, traceback);
        lua_insert(L, function);
        const Clock::time_point began = Clock::now();
        if (calls_deep > 0) {
            spent_this_frame.at(running) += began - charged_until;
        }
        charged_until = began;
        const size_t outer = running;
        const char* const outer_what = running_what;
        running = owner;
        running_what = what;
        if (calls_deep++ == 0) {
            call_began = began;
        }
        fault_mod = 0;
        memory_refused_to = 0;
        const int status = lua_pcall(L, arguments, results, function);
        calls_deep--;
        const Clock::time_point ended = Clock::now();
        spent_this_frame.at(owner) += ended - charged_until;
        charged_until = ended;
        running = outer;
        running_what = outer_what;
        if (status != LUA_OK) {
            const char* text = lua_tostring(L, -1);
            const std::string fault = status == LUA_ERRMEM ? "the memory all mods may hold is used up"
                                      : text != nullptr    ? text
                                                           : "a fault";
            lua_pop(L, 1);
            // The mod whose code raised it, as the message handler found it, or whose call ran out of memory (Lua
            // calls no handler then); else the mod whose function was called.
            const size_t culprit = status == LUA_ERRRUN && fault_mod != 0      ? fault_mod
                                   : status == LUA_ERRMEM && memory_refused_to != 0 ? memory_refused_to
                                                                                   : owner;
            if (!stopping) { // the stop is said once, by settle
                report_fault(what, culprit, fault);
            }
        }
        lua_remove(L, function);
        if (calls_deep == 0) {
            settle(owner);
        }
        return status == LUA_OK;
    }

    std::string utf8(const std::u8string& text) {
        return { text.begin(), text.end() };
    }

    // A mod's file as Lua names its chunk: "<the mod's id>/<its path in the mod>", or "<its file>" for a mod of one.
    std::string chunk_name(const modlist::Mod& mod, const std::string& file) {
        return mod.is_directory ? mod.id + "/" + file : file;
    }

    // Runs a file of a mod with the mod's globals, unless it was run already, and leaves on the stack what it gave:
    // true for a file that gave nothing, nil for one that failed or is being run now (a loop of requires). Each
    // mod has globals of its own, which fall back on the shared ones, as in sm64coopdx: two mods' `local`-less names
    // do not meet.
    void run_once(lua_State* L, const modlist::Mod& mod, const std::string& file, const std::string& chunk) {
        const std::string& mod_id = mod.id;
        lua_getfield(L, LUA_REGISTRYINDEX, loaded_key);
        if (lua_getfield(L, -1, chunk.c_str()) != LUA_TNIL) {
            if (lua_islightuserdata(L, -1)) {
                complain(chunk + " is asked for while it is being run, or after it failed");
                lua_pop(L, 1);
                lua_pushnil(L);
            }
            lua_remove(L, -2);
            return;
        }
        lua_pop(L, 1);
        lua_pushlightuserdata(L, const_cast<char*>(&being_loaded));
        lua_setfield(L, -2, chunk.c_str());

        const std::optional<std::string> read = modlist::read(mod, file);
        std::string source = read.value_or(std::string{});
        if (source.starts_with("\xEF\xBB\xBF")) {
            source.erase(0, 3); // a byte order mark, which Lua takes only from a file it opens itself
        }
        bool good = read.has_value();
        if (!good) {
            complain(chunk + " could not be read");
        } else if (luaL_loadbufferx(L, source.data(), source.size(), ("@" + chunk).c_str(), "t") != LUA_OK) {
            report_fault("reading its file", loaded_by_id.at(mod_id), lua_tostring(L, -1));
            lua_pop(L, 1);
            good = false;
        } else {
            lua_getfield(L, LUA_REGISTRYINDEX, environments_key);
            lua_getfield(L, -1, mod_id.c_str());
            lua_remove(L, -2);
            lua_setupvalue(L, -2, 1);
            good = call(L, 0, 1, chunk.c_str());
        }
        if (!good) {
            lua_pushnil(L);
        } else {
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_pushboolean(L, 1);
            }
            lua_pushvalue(L, -1);
            lua_setfield(L, -3, chunk.c_str());
        }
        lua_remove(L, -2);
    }

    // require(name), a mod's own: the file of that name in the mod, with or without ".lua", from the folder of the
    // file that asks, as sm64coopdx finds it. The files in a mod's folders below its top are run only so.
    int l_require(lua_State* L) {
        const std::string id = lua_tostring(L, lua_upvalueindex(1));
        const auto loaded_as = loaded_by_id.find(id);
        if (loaded_as == loaded_by_id.end()) {
            return 0;
        }
        const modlist::Mod& mod = loaded[loaded_as->second].info;
        if (lua_isstring(L, 1) == 0) {
            complain(place(L) + "require: it takes a file's name");
            return 0;
        }
        std::string name = lua_tostring(L, 1);
        if (!name.ends_with(".lua")) {
            name += ".lua";
        }
        // The chunk that asks is "<id>/<its path in the mod>". Paths are UTF-8 in Lua, as the mods' names are.
        const auto path_of = [](const std::string& text) {
            return std::filesystem::path{ std::u8string_view{ reinterpret_cast<const char8_t*>(text.data()), text.size() } };
        };
        lua_Debug asker;
        std::filesystem::path from;
        if (lua_getstack(L, 1, &asker) != 0 && lua_getinfo(L, "S", &asker) != 0 && asker.source[0] == '@') {
            from = path_of(asker.source + 1).parent_path().lexically_relative(path_of(id));
        }
        const std::filesystem::path wanted = (from / path_of(name)).lexically_normal();
        const std::string file = utf8(wanted.generic_u8string());
        if (wanted.empty() || *wanted.begin() == ".." || wanted.is_absolute() || !modlist::has(mod, file)) {
            complain(place(L) + "require: the mod has no file " + file);
            return 0;
        }
        run_once(L, mod, file, id + "/" + file);
        return 1;
    }

    // The table of the globals every mod shares (`_G`, sealed below), in the registry.
    constexpr const char* shared_key = "b3313.shared";

    void load_mod(lua_State* L, const modlist::Mod& mod) {
        say("loading " + mod.name + " (" + mod.folder_name + ")");
        lua_pushstring(L, mod.id.c_str());
        lua_setfield(L, LUA_REGISTRYINDEX, "b3313.current_mod");

        // The mod's globals: a name it sets without `_G` is its own, and one it reads and has not set is the shared
        // one, as in sm64coopdx. It has no `_G` of its own, so `_G` is the shared table, where a mod puts what it
        // gives other mods (`_G.charSelect = …`).
        lua_newtable(L);
        lua_newtable(L);
        lua_getfield(L, LUA_REGISTRYINDEX, shared_key);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        // Its own sync tables, as each mod has in sm64coopdx.
        lua_rawgeti(L, LUA_REGISTRYINDEX, make_sync);
        lua_pushinteger(L, static_cast<lua_Integer>(loaded_by_id.at(mod.id)));
        if (lua_pcall(L, 1, 2, 0) == LUA_OK) {
            lua_setfield(L, -3, "gPlayerSyncTable");
            lua_setfield(L, -2, "gGlobalSyncTable");
        } else {
            say("the sync tables of " + mod.name + ": " + lua_tostring(L, -1), true);
            lua_pop(L, 1);
        }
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
            lua_pushstring(L, mod.id.c_str());
            lua_pushcclosure(L, entry.func, 1);
            lua_setfield(L, -2, entry.name);
        }
        // And of the functions that add to the mod menu, which know whose elements they add and of which kind.
        static const std::pair<const char*, overlay::Kind> menu[] = {
            { "hook_mod_menu_text", overlay::Kind::Text },         { "hook_mod_menu_button", overlay::Kind::Button },
            { "hook_mod_menu_checkbox", overlay::Kind::Checkbox }, { "hook_mod_menu_slider", overlay::Kind::Slider },
            { "hook_mod_menu_inputbox", overlay::Kind::Inputbox },
        };
        for (const auto& [function_name, kind] : menu) {
            lua_pushstring(L, mod.name.c_str());
            lua_pushinteger(L, static_cast<lua_Integer>(kind));
            lua_pushcclosure(L, l_hook_mod_menu, 2);
            lua_setfield(L, -2, function_name);
        }
        if (mod.is_directory) {
            lua_pushstring(L, mod.id.c_str());
            lua_pushcclosure(L, l_require, 1);
            lua_setfield(L, -2, "require");
        }
        lua_getfield(L, LUA_REGISTRYINDEX, environments_key);
        lua_insert(L, -2);
        lua_setfield(L, -2, mod.id.c_str());
        lua_pop(L, 1);
        // The files at the mod's top, in their order; one of them that another has required already is not run twice.
        for (const std::string& file : mod.files) {
            run_once(L, mod, file, chunk_name(mod, file));
            lua_pop(L, 1);
        }
    }

    // --- What every mod shares, sealed ---

    // Lua's own functions and libraries, and the API's names, are the same for every mod, as in sm64coopdx. Unlike
    // there, no mod can replace them for the others: `_G` takes new names (what a mod gives others) and refuses the
    // built-in ones; `string`, `math`, `table`, `coroutine` and `utf8` take new functions (sm64coopdx's mods add
    // `string.split` and such, for every mod, and for methods on strings) and refuse replacing their own; the string
    // metatable is locked; and rawset, rawget and setmetatable respect all of it. A mod still replaces any of them for
    // itself alone by setting the name without `_G`, as it always could.
    constexpr const char* sealed_key = "b3313.sealed"; // a weak table: each sealed table to true

    bool is_sealed(lua_State* L, int index) {
        if (lua_type(L, index) != LUA_TTABLE) {
            return false;
        }
        index = lua_absindex(L, index);
        lua_getfield(L, LUA_REGISTRYINDEX, sealed_key);
        lua_pushvalue(L, index);
        const bool sealed = lua_rawget(L, -2) != LUA_TNIL;
        lua_pop(L, 2);
        return sealed;
    }

    void mark_sealed(lua_State* L, int index) {
        index = lua_absindex(L, index);
        lua_getfield(L, LUA_REGISTRYINDEX, sealed_key);
        lua_pushvalue(L, index);
        lua_pushboolean(L, 1);
        lua_rawset(L, -3);
        lua_pop(L, 1);
    }

    // A library's table to a mod: upvalue 1 is Lua's table, 2 its own names when sealed, 3 the library's name.
    int library_newindex(lua_State* L) {
        lua_pushvalue(L, 2);
        if (lua_rawget(L, lua_upvalueindex(2)) != LUA_TNIL) {
            return luaL_error(L, "%s.%s is the same for every mod and cannot be replaced: give yours another name",
                              lua_tostring(L, lua_upvalueindex(3)), luaL_tolstring(L, 2, nullptr));
        }
        lua_settop(L, 3);
        lua_rawset(L, lua_upvalueindex(1));
        return 0;
    }

    // pairs(t) of a sealed table: upvalue 1 is the table gone through.
    int sealed_pairs(lua_State* L) {
        lua_getglobal(L, "next");
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_pushnil(L);
        return 3;
    }

    // The names of a library as Lua opened it, kept before the prelude adds sm64coopdx's to it: only these are sealed,
    // as mods written before sm64coopdx had a helper of its own (math.clamp and the like) define their own, for every
    // mod, as they do there.
    std::string lua_names_key(const char* library) {
        return std::string{ "b3313.lua_names." } + library;
    }

    void keep_lua_names(lua_State* L, const char* library) {
        const int table = lua_gettop(L);
        lua_newtable(L);
        lua_pushnil(L);
        while (lua_next(L, table) != 0) {
            lua_pop(L, 1);
            lua_pushvalue(L, -1);
            lua_pushboolean(L, 1);
            lua_rawset(L, -4);
        }
        lua_setfield(L, LUA_REGISTRYINDEX, lua_names_key(library).c_str());
    }

    // Leaves in place of the library table at the stack's top the table mods are given for it.
    void seal_library(lua_State* L, const char* name) {
        const int library = lua_gettop(L);
        lua_newtable(L); // what mods see
        lua_newtable(L); // its metatable
        lua_pushvalue(L, library);
        lua_setfield(L, -2, "__index");
        lua_pushvalue(L, library);
        lua_getfield(L, LUA_REGISTRYINDEX, lua_names_key(name).c_str());
        lua_pushstring(L, name);
        lua_pushcclosure(L, library_newindex, 3);
        lua_setfield(L, -2, "__newindex");
        lua_pushvalue(L, library);
        lua_pushcclosure(L, sealed_pairs, 1);
        lua_setfield(L, -2, "__pairs");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_setmetatable(L, -2);
        mark_sealed(L, -1);
        lua_replace(L, library);
    }

    // Whether a name is built in: Lua's, the API's, or one of the game's names the API reads lazily.
    bool is_built_in(lua_State* L, int key) {
        if (lua_type(L, key) != LUA_TSTRING) {
            return false;
        }
        key = lua_absindex(L, key);
        lua_pushglobaltable(L);
        lua_pushvalue(L, key);
        const bool built_in = lua_gettable(L, -2) != LUA_TNIL;
        lua_pop(L, 2);
        return built_in;
    }

    // `_G.name = value`, for a name `_G` does not have yet: a new name is given to every mod, a built-in one refused.
    int shared_newindex(lua_State* L) {
        if (is_built_in(L, 2)) {
            return luaL_error(L, "_G.%s is the same for every mod and cannot be replaced: set it without _G to change it "
                                 "for this mod alone",
                              lua_tostring(L, 2));
        }
        lua_settop(L, 3);
        lua_rawset(L, 1);
        return 0;
    }

    // pairs(_G): the names mods gave, then the built-in ones they do not hide. Lua's `next` goes on from a key in the
    // table it came from, so a key the shared table has is gone on from there, and any other from the globals.
    int shared_next(lua_State* L) {
        lua_settop(L, 2);
        lua_getfield(L, LUA_REGISTRYINDEX, shared_key);
        const int shared = lua_gettop(L);
        lua_pushglobaltable(L);
        const int globals = lua_gettop(L);
        bool in_shared = lua_isnil(L, 2);
        if (!in_shared) {
            lua_pushvalue(L, 2);
            in_shared = lua_rawget(L, shared) != LUA_TNIL;
            lua_pop(L, 1);
        }
        lua_pushvalue(L, 2);
        if (in_shared) {
            if (lua_next(L, shared) != 0) {
                return 2;
            }
            lua_pushnil(L); // the shared names are done: the built-in ones from their first
        }
        while (lua_next(L, globals) != 0) {
            lua_pushvalue(L, -2);
            if (lua_rawget(L, shared) == LUA_TNIL) {
                lua_pop(L, 1);
                return 2;
            }
            lua_pop(L, 2);
        }
        lua_pushnil(L);
        return 1;
    }

    int shared_pairs(lua_State* L) {
        lua_pushcfunction(L, shared_next);
        lua_getfield(L, LUA_REGISTRYINDEX, shared_key);
        lua_pushnil(L);
        return 3;
    }

    // Lua's rawset, rawget and setmetatable (5.3.6's lbaselib.c), with what the seal adds. Written whole rather than
    // calling Lua's own, so that a wrong argument is named as Lua names it, "bad argument #1 to 'rawset'".

    // rawset and rawget of a sealed table go through its guard.
    int l_rawset(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_checkany(L, 2);
        luaL_checkany(L, 3);
        lua_settop(L, 3);
        if (is_sealed(L, 1)) {
            lua_settable(L, 1);
        } else {
            lua_rawset(L, 1);
        }
        return 1;
    }

    int l_rawget(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_checkany(L, 2);
        lua_settop(L, 2);
        if (is_sealed(L, 1)) {
            lua_gettable(L, 1);
        } else {
            lua_rawget(L, 1);
        }
        return 1;
    }

    // setmetatable refuses a metatable with __gc: a finalizer runs with Lua's hooks off, so one that loops would hold
    // the game for good, and inside whichever mod's call starts a collection, which its error would be blamed on.
    // No sm64coopdx mod found uses one (2026-12-08).
    int l_setmetatable(lua_State* L) {
        const int type = lua_type(L, 2);
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_argcheck(L, type == LUA_TNIL || type == LUA_TTABLE, 2, "nil or table expected");
        if (luaL_getmetafield(L, 1, "__metatable") != LUA_TNIL) {
            return luaL_error(L, "cannot change a protected metatable");
        }
        if (type == LUA_TTABLE) {
            lua_pushliteral(L, "__gc");
            if (lua_rawget(L, 2) != LUA_TNIL) {
                return luaL_error(L, "setmetatable: a metatable with __gc is refused, as finalizers are not run here");
            }
            lua_pop(L, 1);
        }
        lua_settop(L, 2);
        lua_setmetatable(L, 1);
        return 1;
    }

    // xpcall runs the mod's message handler for every error but the one that ends a call that ran too long. That
    // error is raised inside Lua's hook (watch), and Lua runs a message handler before it catches the error, while its
    // hooks are still off: a handler that looped then would hold the game for good.
    int guarded_handler(lua_State* L) {
        if (!stopping) {
            lua_pushvalue(L, lua_upvalueindex(1));
            lua_insert(L, 1);
            lua_call(L, lua_gettop(L) - 1, 1);
        }
        return 1;
    }

    int finish_xpcall(lua_State* L, int /*status*/, lua_KContext /*unused*/) {
        return lua_gettop(L);
    }

    // Lua's own xpcall is upvalue 1.
    int l_xpcall(lua_State* L) {
        luaL_checktype(L, 2, LUA_TFUNCTION);
        lua_pushvalue(L, 2);
        lua_pushcclosure(L, guarded_handler, 1);
        lua_replace(L, 2);
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        // With a continuation, as a coroutine may yield inside an xpcall.
        lua_callk(L, lua_gettop(L) - 1, LUA_MULTRET, 0, finish_xpcall);
        return finish_xpcall(L, LUA_OK, 0);
    }

    void seal(lua_State* L) {
        lua_getglobal(L, LUA_STRLIBNAME);
        lua_pushnil(L);
        lua_setfield(L, -2, "dump"); // a function's bytecode, of no use where no bytecode is run
        lua_pop(L, 1);
        lua_pushliteral(L, "");
        lua_getmetatable(L, -1);
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_pop(L, 2);
        for (const char* name : { LUA_STRLIBNAME, LUA_MATHLIBNAME, LUA_TABLIBNAME, LUA_COLIBNAME, LUA_UTF8LIBNAME }) {
            lua_getglobal(L, name);
            seal_library(L, name);
            lua_setglobal(L, name);
        }
        lua_register(L, "rawset", l_rawset);
        lua_register(L, "rawget", l_rawget);
        lua_register(L, "setmetatable", l_setmetatable);
        lua_getglobal(L, "xpcall");
        lua_pushcclosure(L, l_xpcall, 1);
        lua_setglobal(L, "xpcall");
        lua_newtable(L); // `_G`: the names mods give one another
        lua_newtable(L);
        lua_pushglobaltable(L);
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, shared_newindex);
        lua_setfield(L, -2, "__newindex");
        lua_pushcfunction(L, shared_pairs);
        lua_setfield(L, -2, "__pairs");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_setmetatable(L, -2);
        mark_sealed(L, -1);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, shared_key);
        lua_setglobal(L, "_G");
    }

    // --- gActiveMods ---

    // The mods that run, as sm64coopdx's `Mod` structs are to a mod: tables to read, from gActiveMods (from 0, made
    // before any mod loads, as there) and get_active_mod(), the same table for a mod in both. Its `basePath` is empty:
    // where the mods folder is on this PC is nothing a mod needs, and nothing the mods' networking may ever carry.
    constexpr const char* active_mods_key = "b3313.active_mods"; // a mod's number to its table

    int read_only_newindex(lua_State* L) {
        return luaL_error(L, "a mod's fields are read-only");
    }

    void push_mod_table(lua_State* L, size_t number) {
        const modlist::Mod& mod = loaded.at(number).info;
        lua_newtable(L); // what mods see
        lua_newtable(L); // its metatable
        lua_newtable(L); // the fields
        const auto text = [L](const char* field, const std::string& value) {
            if (!value.empty()) { // sm64coopdx's field is nil where the header has none
                lua_pushstring(L, value.c_str());
                lua_setfield(L, -2, field);
            }
        };
        const auto number_field = [L](const char* field, lua_Integer value) {
            lua_pushinteger(L, value);
            lua_setfield(L, -2, field);
        };
        const auto flag = [L](const char* field, bool value) {
            lua_pushboolean(L, static_cast<int>(value));
            lua_setfield(L, -2, field);
        };
        text("name", mod.header_name);
        text("incompatible", mod.incompatible);
        text("category", mod.category);
        text("description", mod.header_description);
        text("relativePath", mod.folder_name);
        lua_pushliteral(L, "");
        lua_setfield(L, -2, "basePath");
        number_field("index", static_cast<lua_Integer>(number - 1));
        number_field("fileCount", static_cast<lua_Integer>(mod.all_files.size()));
        number_field("fileCapacity", static_cast<lua_Integer>(mod.all_files.size()));
        number_field("size", static_cast<lua_Integer>(mod.size));
        number_field("customBehaviorIndex", 0);
        flag("isDirectory", mod.is_directory);
        flag("enabled", true);
        flag("selectable", true);
        flag("renderBehindHud", false);
        flag("pausable", mod.pausable);
        flag("ignoreScriptWarnings", mod.ignore_script_warnings);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, "__index");
        lua_pushcclosure(L, sealed_pairs, 1);
        lua_setfield(L, -2, "__pairs");
        lua_pushcfunction(L, read_only_newindex);
        lua_setfield(L, -2, "__newindex");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_setmetatable(L, -2);
        mark_sealed(L, -1);
    }

    void make_active_mods(lua_State* L) {
        lua_newtable(L); // gActiveMods
        lua_newtable(L); // by number
        for (size_t number = 1; number < loaded.size(); number++) {
            push_mod_table(L, number);
            lua_pushvalue(L, -1);
            lua_rawseti(L, -3, static_cast<lua_Integer>(number));
            lua_rawseti(L, -3, static_cast<lua_Integer>(number - 1));
        }
        lua_setfield(L, LUA_REGISTRYINDEX, active_mods_key);
        lua_setglobal(L, "gActiveMods");
    }

    void push_active_mod(lua_State* L, size_t number) {
        lua_getfield(L, LUA_REGISTRYINDEX, active_mods_key);
        lua_rawgeti(L, -1, static_cast<lua_Integer>(number));
        lua_remove(L, -2);
    }

    // get_active_mod(): the mod whose function this layer is running (its file, while it loads), as sm64coopdx's is
    // the mod whose hook it runs.
    int l_get_active_mod(lua_State* L) {
        push_active_mod(L, running);
        return 1;
    }

    // get_mod_files(mod, folder): the mod's files under the folder, or all of them, from 1, by their paths in the mod.
    int l_get_mod_files(lua_State* L) {
        lua_newtable(L);
        lua_getfield(L, 1, "index");
        const lua_Integer index = lua_isinteger(L, -1) != 0 ? lua_tointeger(L, -1) : -1;
        lua_pop(L, 1);
        if (index < 0 || static_cast<size_t>(index) + 1 >= loaded.size()) {
            return 1;
        }
        const size_t number = static_cast<size_t>(index) + 1;
        push_active_mod(L, number);
        const bool is_that_mod = lua_rawequal(L, -1, 1) != 0;
        lua_pop(L, 1);
        if (!is_that_mod) {
            return 1;
        }
        std::string folder = lua_isstring(L, 2) != 0 ? lua_tostring(L, 2) : "";
        std::replace(folder.begin(), folder.end(), '\\', '/');
        if (!folder.empty() && folder.back() != '/') {
            folder += '/';
        }
        lua_Integer at = 1;
        for (const std::string& file : loaded[number].info.all_files) {
            if (file.starts_with(folder)) {
                lua_pushstring(L, file.c_str());
                lua_rawseti(L, -2, at++);
            }
        }
        return 1;
    }

    // --- Starting after a crash ---

    // A mod can stop the whole game (a pointer it wrote that the game then follows to nowhere), and one that does so
    // as the game starts would stop it at every start. So, as Don't Starve Together has it: while mods run, a mark is
    // in the mods folder, taken away once the game has played a minute with them, or when it closes. A start that
    // finds it runs no mod that time, says so, and takes it away, so that the start after runs them again. A crash
    // while a mod's function runs leaves the mark however late it comes, with what ran (a2ae_lua::note_crash).
    constexpr const char* mark_name = "game-running.txt";
    constexpr std::chrono::seconds mark_kept{ 60 };
    std::filesystem::path mark_path;   // the mark's, while mods run
    bool mark_there = false;
    Clock::time_point mods_began;

    void take_mark_away() {
        if (mark_there) {
            mark_there = false;
            std::error_code error;
            std::filesystem::remove(mark_path, error);
        }
    }

    // What the mark a start found says: the game before stopped with mods running, and, if it was in a mod's
    // function, which and what it ran.
    struct Stopped {
        bool before = false;
        std::string mod_id;
        std::string mod_name;
        std::string what;
    };

    Stopped read_mark(const std::filesystem::path& path) {
        Stopped stopped;
        std::error_code error;
        if (!std::filesystem::exists(path, error)) {
            return stopped;
        }
        stopped.before = true;
        {
            std::ifstream file{ path };
            for (std::string line; std::getline(file, line);) {
                for (auto [key, value] : { std::pair{ "mod: ", &stopped.mod_id }, std::pair{ "name: ", &stopped.mod_name },
                                           std::pair{ "ran: ", &stopped.what } }) {
                    if (line.starts_with(key)) {
                        *value = line.substr(std::strlen(key));
                    }
                }
            }
        } // closed, as Windows removes no file that is open
        if (!std::filesystem::remove(path, error)) {
            say("could not take away " + std::string{ mark_name } + " in the mods folder: the next start runs no mod either", true);
        }
        return stopped;
    }

    // When the game before stopped, as the chat and the list say it: " while <mod> ran <what>", or what the mark
    // says by being there.
    std::string when_it_stopped(const Stopped& stopped) {
        return stopped.mod_name.empty() ? " within a minute of starting with mods"
                                        : " while " + stopped.mod_name + " ran " + stopped.what;
    }

    void leave_mark() {
        std::ofstream file{ mark_path, std::ios::trunc };
        file << "B3313 Recompiled is running with mods. If the game stops before it takes this file away, the next "
                "start runs without them.\n";
        mark_there = file.good();
        mods_began = Clock::now();
        static const bool at_exit = std::atexit(take_mark_away) == 0;
        (void)at_exit;
    }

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
        net::Sha256 hash;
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
        void players(const net::Players& players) override {
            session_players = players;
            overlay::players(players);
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
        constexpr const char* opens = "F2, or L while paused, opens the mods menu";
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
        const auto found = chat_commands.find(name);
        if (found == chat_commands.end()) {
            overlay::message("Unrecognized chat command: /" + name);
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
        case overlay::Sound::Move: id = 0x7000F881; break;   // SOUND_MENU_CHANGE_SELECT
        case overlay::Sound::Choose: id = 0x70110081; break; // SOUND_MENU_CLICK_FILE_SELECT
        case overlay::Sound::Open: id = 0x7002FF81; break;   // SOUND_MENU_PAUSE
        case overlay::Sound::Close: id = 0x7003FF81; break;  // SOUND_MENU_PAUSE_2
        case overlay::Sound::In: id = 0x70060081; break;     // SOUND_MENU_CAMERA_ZOOM_IN
        case overlay::Sound::Out: id = 0x70070081; break;    // SOUND_MENU_CAMERA_ZOOM_OUT
        case overlay::Sound::Refuse: id = 0x700E0081; break; // SOUND_MENU_CAMERA_BUZZ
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
        for (int index = 1; index <= puppet_count; index++) {
            overlay::Seen& seen = scene.others.at(static_cast<size_t>(index - 1));
            const uint32_t slot = player_slot(index);
            if (slot == 0) {
                continue;
            }
            seen.in_game = true;
            seen.level = static_cast<int16_t>(read_u16(slot + slot_level));
            seen.area = read_u8(slot + slot_area);
            seen.health = told_health(index);
            const uint32_t object = player_is_here(index) ? read_u32(slot - 4) : 0;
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
                return index >= 0 ? hud_picture(0, index) : 0;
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
        const uint32_t size = data::types[type_controller].size;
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
} // namespace

void a2ae_lua::set_program_version(std::string_view version) {
    program_version = version;
}

void a2ae_lua::note_crash() {
    static bool noted = false;
    if (noted || std::this_thread::get_id() != mods_thread || calls_deep == 0 || mark_path.empty() || running == 0) {
        return;
    }
    noted = true;
    // Into the mark, made anew if it was taken away: C's own file functions, as the crash may have left anything
    // that allocates unsure.
#ifdef _WIN32
    std::FILE* file = _wfopen(mark_path.c_str(), L"ab");
#else
    std::FILE* file = std::fopen(mark_path.c_str(), "ab");
#endif
    if (file == nullptr) {
        return;
    }
    const modlist::Mod& mod = loaded[running].info;
    std::fprintf(file, "mod: %s\nname: %s\nran: %s\n", mod.id.c_str(), mod.name.c_str(), running_what);
    std::fclose(file);
}

const uint8_t* a2ae_lua::skip_function() {
    return &skip_flag;
}

void a2ae_lua::clear_skip() {
    skip_flag = 0;
}

std::span<const a2ae_lua::GameHook> a2ae_lua::game_hooks() {
    // With no mod to run the game is given no hook of this layer's, and is the game it is without it, but for the three
    // the session's chat and players are drawn by when a bridge links the game to a session: where the link opens,
    // where the controllers have been read (the list's button), and where the frame's drawing ends. A hook is known by
    // its place in the list, so the others stay in it, named nothing.
    static const std::vector<GameHook> hooks = [] {
        std::vector<GameHook> all = hook_list();
        if (!modlist::find().empty()) {
            return all;
        }
        if (getenv("B3313_MOD_LINK") == nullptr) {
            return std::vector<GameHook>{};
        }
        for (size_t hook = 0; hook < all.size(); hook++) {
            if (hook != GameLoopBegin && hook != FrameListEndBegin && hook != ControllersEnd) {
                all[hook].func = "";
            }
        }
        return all;
    }();
    return hooks;
}

void a2ae_lua::run_frame(uint8_t* rdram, recomp_context* ctx) {
    if (state == nullptr) {
        if (chat_alone) {
            game_rdram = rdram;
            draw::begin_frame(rdram, overlay::window_height());
            net::turn();
        }
        return;
    }
    game_rdram = rdram;
    recomp_context* const outer = game_ctx;
    game_ctx = ctx;
    Timed::frame();
    tally_frame();
    if (mark_there && Clock::now() - mods_began > mark_kept) {
        take_mark_away();
    }
    const Timed timed;
    if (lua_checkstack(state, stack_for_a_hook) == 0) {
        game_ctx = outer;
        return;
    }
    draw::begin_frame(rdram, overlay::window_height());
    mirror_players();
    net::turn(); // what the session sent, before the mods run this frame
    trade_marios();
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
        if (chat_alone && hook == FrameListEndBegin) {
            overlay::draw(list_handlers());
            call_drawn_list();
        } else if (chat_alone && hook == ControllersEnd) {
            take_list_button();
        }
        game_ctx = outer;
        return;
    }
    const Timed timed;
    lua_State* L = state;
    // The game may have come here from inside a mod's call of one of its functions, with that call's values on
    // Lua's stack and only what Lua promises a function left free.
    if (lua_checkstack(L, stack_for_a_hook) == 0) {
        game_ctx = outer;
        return;
    }
    const auto a0 = static_cast<uint32_t>(ctx->r4);
    const auto a1 = static_cast<uint32_t>(ctx->r5);
    const auto a2 = static_cast<uint32_t>(ctx->r6);
    // Most hooks are for one event, and with nobody hooked to it there is nothing to make for Lua.
    switch (hook) {
    case MarioUpdateBegin:
        action_rounds = 0;
        if (heard(BEFORE_MARIO_UPDATE)) {
            push_local_mario();
            call_event(BEFORE_MARIO_UPDATE, 1);
        }
        break;
    case MarioUpdateEnd:
        if (heard(MARIO_UPDATE)) {
            push_local_mario();
            call_event(MARIO_UPDATE, 1);
        }
        break;
    case SetActionBegin:
        // BEFORE_SET_MARIO_ACTION(m, action, argument): the last number answered has the say. 1 leaves Mario's
        // action as it is, with the game told it was set; any other but 0 is the action he takes instead.
        if (!heard(BEFORE_SET_MARIO_ACTION)) {
            break;
        }
        push_struct(L, type_mario, a0);
        lua_pushinteger(L, a1);
        lua_pushinteger(L, a2);
        if (call_event_for_result(BEFORE_SET_MARIO_ACTION, 3, LUA_TNUMBER, Wins::Last)) {
            const auto action = static_cast<uint32_t>(to_integer(L, -1));
            lua_pop(L, 1);
            if (action == 1) {
                skip_function_with(ctx, 1);
            } else if (action != 0) {
                ctx->r5 = reg(action);
            }
        }
        break;
    case SetActionEnd:
        if (heard(ON_SET_MARIO_ACTION)) {
            push_local_mario();
            call_event(ON_SET_MARIO_ACTION, 1);
        }
        break;
    case LevelInitEnd: call_level_event(ON_LEVEL_INIT); break;
    case AfterWarpEnd:
        call_level_event(ON_WARP);
        call_event(ON_SYNC_VALID, 0);
        break;
    case HudRenderBegin:
        // Behind the game's HUD, which hud_hide has the game leave out.
        call_event(ON_HUD_RENDER_BEHIND, 0, reset_hud);
        call_drawn_list();
        if (hud_hidden) {
            skip_function_with(ctx, 0);
        }
        break;
    case FrameListEndBegin:
        // The frame's list is about to be ended: what mods draw, and over it the list of mods, the chat and the
        // notices, go over everything.
        call_event(ON_HUD_RENDER, 0, reset_hud);
        overlay::draw(list_handlers());
        call_drawn_list();
        break;
    case ControllersEnd:
        // The game has read its controllers. The list over the game takes them first, and while it is open the
        // game reads them as untouched; the list of players is held up by them.
        if (overlay::input(read_pad(), list_handlers())) {
            still_controllers();
        }
        take_list_button();
        break;
    case GravityBegin:
        // apply_gravity(m): an action's gravity function is run in its place, unless it answers -1.
        if (const auto found = action_hooks.find(read_u32(a0 + mario_action_offset));
            found != action_hooks.end() && ask_action_hooks(L, found->second.gravity, a0, "a Mario action's gravity") != Answer::NotMine) {
            skip_function_with(ctx, 0);
        }
        break;
    case LavaBoostBegin:
    case QuicksandBegin:
    case HorizontalWindBegin:
    case VerticalWindBegin:
    case WindyGroundBegin:
        // ALLOW_HAZARD_SURFACE(m, hazard): false and the game's function for the hazard is not run.
        if (!heard(ALLOW_HAZARD_SURFACE) || !at_hazard(hook, a0)) {
            break;
        }
        push_struct(L, type_mario, a0);
        lua_pushinteger(L, hazard_types[hook - LavaBoostBegin]);
        if (event_refuses(ALLOW_HAZARD_SURFACE, 2)) {
            if (hook == QuicksandBegin) {
                // As sm64coopdx does for a refused quicksand: Mario is not in it at all.
                static const uint32_t quicksand_depth = offset_of("MarioState", "quicksandDepth");
                write_f32(a0 + quicksand_depth, 0);
            }
            skip_function_with(ctx, 0);
        }
        break;
    case WaterPlungeBegin:
        // ALLOW_FORCE_WATER_ACTION(m, whether he is in a water action): the game is about to have Mario plunge.
        if (!heard(ALLOW_FORCE_WATER_ACTION)) {
            break;
        }
        push_struct(L, type_mario, a0);
        lua_pushboolean(L, 0);
        if (event_refuses(ALLOW_FORCE_WATER_ACTION, 2)) {
            skip_function_with(ctx, 0);
        }
        break;
    case ObjectUnloadBegin:
        if (heard(ON_OBJECT_UNLOAD)) {
            push_struct(L, type_object, a0);
            call_event(ON_OBJECT_UNLOAD, 1);
        }
        break;
    case ObjectLoadEnd:
        if (const auto object = static_cast<uint32_t>(ctx->r2); object != 0) {
            forget_custom_fields(L, object);
            if (heard(ON_OBJECT_LOAD)) {
                push_struct(L, type_object, object);
                call_event(ON_OBJECT_LOAD, 1);
            }
        }
        break;
    case CameraModeBegin: {
        // ON_SET_CAMERA_MODE(camera, mode, frames): false and the camera keeps its mode.
        static const uint16_t type_camera = type_index("Camera");
        if (!heard(ON_SET_CAMERA_MODE)) {
            break;
        }
        push_struct(L, type_camera, a0);
        lua_pushinteger(L, static_cast<int16_t>(a1));
        lua_pushinteger(L, static_cast<int16_t>(a2));
        if (event_refuses(ON_SET_CAMERA_MODE, 3)) {
            skip_function_with(ctx, 0);
        }
        break;
    }
    case CameraAngleBegin:
    case ScreenTransitionBegin:
    case DialogBegin:
    case DialogInvertedBegin:
    case DialogResponseBegin: {
        // ON_CHANGE_CAMERA_ANGLE(angle), ON_SCREEN_TRANSITION(type), ON_DIALOG(dialog): false and it does not happen.
        // The game also calls set_cam_angle with 0 to ask which angle the camera has, which changes none.
        const Event event = hook == CameraAngleBegin ? ON_CHANGE_CAMERA_ANGLE : hook == ScreenTransitionBegin ? ON_SCREEN_TRANSITION : ON_DIALOG;
        if (!heard(event) || (hook == CameraAngleBegin && a0 != 1 && a0 != 2)) {
            break;
        }
        lua_pushinteger(L, static_cast<int16_t>(a0));
        if (event_refuses(event, 1)) {
            skip_function_with(ctx, 0);
        }
        break;
    }
    case InitiateWarpBegin:
        // BEFORE_WARP(level, area, node, argument): the first table answered names another place to go.
        if (!heard(BEFORE_WARP)) {
            break;
        }
        lua_pushinteger(L, static_cast<int16_t>(a0));
        lua_pushinteger(L, static_cast<int16_t>(a1));
        lua_pushinteger(L, static_cast<int16_t>(a2));
        lua_pushinteger(L, static_cast<int32_t>(ctx->r7));
        if (call_event_for_result(BEFORE_WARP, 4, LUA_TTABLE, Wins::First)) {
            const auto named = [&](const char* name, gpr& argument) {
                if (lua_getfield(L, -1, name) == LUA_TNUMBER) {
                    argument = reg(static_cast<uint32_t>(to_integer(L, -1)));
                }
                lua_pop(L, 1);
            };
            named("destLevel", ctx->r4);
            named("destArea", ctx->r5);
            named("destWarpNode", ctx->r6);
            lua_pop(L, 1);
        }
        break;
    case ActSelectEnd:
        // USE_ACT_SELECT(level): the first true or false answered says whether the game shows its choice of acts.
        if (!heard(USE_ACT_SELECT)) {
            break;
        }
        lua_pushinteger(L, static_cast<int16_t>(read_u16(curr_level)));
        if (call_event_for_result(USE_ACT_SELECT, 1, LUA_TBOOLEAN, Wins::First)) {
            ctx->r2 = reg(static_cast<uint32_t>(lua_toboolean(L, -1)));
            lua_pop(L, 1);
        }
        break;
    case InteractionsEnd:
        if (heard(ON_INTERACTIONS)) {
            push_local_mario();
            call_event(ON_INTERACTIONS, 1);
        }
        break;
    case ObjectUpdateBegin: before_object_update(); break;
    case ObjectUpdateEnd: after_object_update(); break;
    case GroundStepBegin:
    case AirStepBegin:
    case WaterStepBegin:
    case HangStepBegin:
        // BEFORE_PHYS_STEP(m, step type, step argument): the types are sm64coopdx's STEP_TYPE_GROUND (1) to
        // STEP_TYPE_HANG (4), and only the air step has an argument. The first number answered is the step's result,
        // and the game's step is not taken.
        if (!heard(BEFORE_PHYS_STEP)) {
            break;
        }
        push_struct(L, type_mario, a0);
        lua_pushinteger(L, static_cast<lua_Integer>(hook - GroundStepBegin) + 1);
        lua_pushinteger(L, hook == AirStepBegin ? a1 : 0);
        if (call_event_for_result(BEFORE_PHYS_STEP, 3, LUA_TNUMBER, Wins::First)) {
            skip_function_with(ctx, static_cast<uint32_t>(to_integer(L, -1)));
            lua_pop(L, 1);
        }
        break;
    case PlaySoundBegin:
        // ON_PLAY_SOUND(sound, position): the first number answered is the sound played, and NO_SOUND (0) plays none.
        if (own_sound || !heard(ON_PLAY_SOUND)) {
            break;
        }
        lua_pushinteger(L, a0);
        push_struct(L, type_vec3f, a1);
        if (call_event_for_result(ON_PLAY_SOUND, 2, LUA_TNUMBER, Wins::First)) {
            if (const auto sound = static_cast<uint32_t>(to_integer(L, -1)); sound == 0) {
                skip_function_with(ctx, 0);
            } else {
                ctx->r4 = reg(sound);
            }
            lua_pop(L, 1);
        }
        break;
    case TriggerWarpBegin:
        // level_trigger_warp(m, warpOp): a death is one of two of its operations. ON_DEATH(m): false keeps Mario
        // from it.
        if ((a1 == warp_op_death || a1 == warp_op_warp_floor) && heard(ON_DEATH)) {
            push_struct(L, type_mario, a0);
            if (event_refuses(ON_DEATH, 1)) {
                skip_function_with(ctx, 0);
            }
        }
        break;
    default:
        if (hook >= ActionGroupFirst && hook < InteractFirst) {
            // The game is about to run Mario's action by its group's function. For an action a mod hooked, the
            // group's own checks are made as the game makes them first, and then the mod's function is run in place
            // of the game's code for the action.
            const auto found = action_hooks.find(read_u32(a0 + mario_action_offset));
            if (++action_rounds > action_rounds_most) {
                complain("Mario's action kept asking for a change a mod refused: this frame's actions were ended");
                skip_function_with(ctx, 0);
            } else if (found != action_hooks.end() && !found->second.every_frame.empty()) {
                if (game_checks_cancel(hook - ActionGroupFirst, a0)) {
                    skip_function_with(ctx, 1);
                } else if (const Answer answer = ask_action_hooks(L, found->second.every_frame, a0, "a Mario action"); answer != Answer::NotMine) {
                    skip_function_with(ctx, answer == Answer::Again ? 1 : 0);
                }
            }
        } else if (hook >= InteractFirst) {
            if ((hook - InteractFirst) % 2 == 0) {
                // ALLOW_INTERACT(m, object, type): false and the game does not interact.
                if (heard(ALLOW_INTERACT)) {
                    push_struct(L, type_mario, a0);
                    push_struct(L, type_object, a2);
                    lua_pushinteger(L, a1);
                    if (event_refuses(ALLOW_INTERACT, 3)) {
                        skip_function_with(ctx, 0);
                        break;
                    }
                }
                interactions.push_back({ a0, a1, a2 });
            } else if (!interactions.empty()) {
                const Interaction interaction = interactions.back();
                interactions.pop_back();
                if (heard(ON_INTERACT)) {
                    // ON_INTERACT(m, object, type, whether the game's handler acted)
                    push_struct(L, type_mario, interaction.mario);
                    push_struct(L, type_object, interaction.object);
                    lua_pushinteger(L, interaction.type);
                    lua_pushboolean(L, static_cast<uint32_t>(ctx->r2) != 0);
                    call_event(ON_INTERACT, 4);
                }
            }
        }
        break;
    }
    game_ctx = outer;
}
