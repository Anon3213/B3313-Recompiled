// The game's variables this program reads and writes itself, by their addresses, which are the same in all three
// versions (syms/a2ae.datasyms.toml gives their names). Each is kept here once, for every file that reads it: the
// runtime's MEM_* macros take one through sm64::game_address.

#ifndef __SM64_VARIABLES_H__
#define __SM64_VARIABLES_H__

#include <cstdint>

namespace sm64::variables {
    inline constexpr uint32_t audio_frame_count = 0x80226B80;   // s32, counted up by the sound thread
    inline constexpr uint32_t global_timer = 0x8032D5D4;        // gGlobalTimer, u32: the game's frame count
    inline constexpr uint32_t loaded_models = 0x8032DDC4;       // gLoadedGraphNodes: the level's models, by number
    inline constexpr uint32_t curr_save_file = 0x8032DDF4;      // gCurrSaveFileNum, s16
    inline constexpr uint32_t curr_level = 0x8032DDF8;          // gCurrLevelNum, s16: 1 at the menus
    inline constexpr uint32_t menu_state = 0x80331470;          // s8: the open dialog's or menu's state
    inline constexpr uint32_t dialog_scroll = 0x8033147C;       // s16: how far the dialog's text has scrolled
    inline constexpr uint32_t dialog_id = 0x80331484;           // gDialogID, s16: which dialog is open
    inline constexpr uint32_t dialog_page = 0x8033148C;         // s16: where the dialog's page starts in its text
    inline constexpr uint32_t menu_line = 0x80331490;           // s8: the line the menu's cursor is on
    inline constexpr uint32_t menu_mode = 0x803314F8;           // s16: which menu is open (the pause menu...)
    inline constexpr uint32_t global_sound_source = 0x803331F0; // gGlobalSoundSource: where a sound with no place is
    inline constexpr uint32_t controllers = 0x8033AF90;         // gControllers[3]
    inline constexpr uint32_t gfx_sp_task = 0x8033B068;         // the frame's graphics task, an OSTask first
    inline constexpr uint32_t display_list_head = 0x8033B06C;   // gDisplayListHead: the game's next command
    inline constexpr uint32_t gfx_pool_end = 0x8033B070;        // gGfxPoolEnd
    inline constexpr uint32_t mario_states = 0x8033B170;        // gMarioStates[2]
    inline constexpr uint32_t play_mode = 0x8033B238;           // sCurrPlayMode, s16
    inline constexpr uint32_t warp_dest = 0x8033B248;           // sWarpDest: type, level, area, node (u8s), arg (u32)
    inline constexpr uint32_t level_to_start = 0x8033B250;      // D_80339EE0, s16: the level a new file starts in
    inline constexpr uint32_t hud_display = 0x8033B260;         // gHudDisplay
    inline constexpr uint32_t segment_table = 0x8033B400;       // sSegmentTable
    inline constexpr uint32_t curr_area_index = 0x8033BACA;     // gCurrAreaIndex, s16
    inline constexpr uint32_t fov_state = 0x8033C5A0;           // sFOVState: the field of view is the float at 4
    inline constexpr uint32_t lakitu_state = 0x8033C698;        // gLakituState
    inline constexpr uint32_t object_lists = 0x803610E8;        // gObjectLists: the lists' array, an ObjectNode each
    inline constexpr uint32_t mario_object = 0x80361158;        // gMarioObject
    inline constexpr uint32_t current_object = 0x80361160;      // gCurrentObject
} // namespace sm64::variables

#endif
