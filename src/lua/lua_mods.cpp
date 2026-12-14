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

    // The rest of the namespace, a section to a file. They are parts of this one translation unit, not files compiled
    // apart: everything here stays private to it, and its variables are made in the order they come in, as they were
    // when this was one file. Each part uses what the parts before it declare.

#include "lua_mods/memory.inc"

#include "lua_mods/structs.inc"

#include "lua_mods/calls.inc"

#include "lua_mods/objects.inc"

#include "lua_mods/players.inc"

#include "lua_mods/drawing.inc"

#include "lua_mods/menu.inc"

#include "lua_mods/sync.inc"

#include "lua_mods/running.inc"

#include "lua_mods/sealing.inc"

#include "lua_mods/starting.inc"

#include "lua_mods/events.inc"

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
        if (getenv(net::address_variable) == nullptr) {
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
