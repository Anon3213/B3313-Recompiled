# Lua mods

B3313 Recompiled can run mods written in Lua for [sm64coopdx](https://github.com/coop-deluxe/sm64coopdx)'s
[Lua API](https://github.com/coop-deluxe/sm64coopdx/blob/main/docs/lua/lua.md). This page says how, and how much of the
API is here. Mods run on your own game: in an Extended Multiplayer session a mod sees the other players, and nothing a
mod does is sent to them.

**Not in a release yet.** This is on the `lua-mods` branch.

## Using it

Make a folder named `lua-mods` beside the program and put mods in it, laid out as sm64coopdx lays them out: a single
`.lua` file, or a folder with a `main.lua` in it (every `.lua` file at the folder's top is run, in alphabetical order).
With no `lua-mods` folder, or an empty one, the program starts no Lua at all. `B3313_LUA_MODS` names another folder.

**F2** opens a list over the game: each mod's menu (what sm64coopdx shows in its pause menu's mod menu), and the chat
commands mods have (what sm64coopdx takes typed into its chat). The arrow keys move, Enter chooses, Left and Right
change a slider, and F2 closes it. A command is chosen from the list or typed after "Type a command"; either way what
follows its name is typed, then Enter. While the list is open the game's controller reads as untouched. Typing takes
the keys as a US keyboard has them. With Extended Multiplayer its own keys still work while the list is open: T and /
open its chat, so there a command's name is better chosen from the list than typed.

What mods say in the chat (`djui_chat_message_create`) is shown at the lower left for a few seconds. What mods print,
and anything of the API a mod uses that is not here, is written to the program's output with `lua:` before it. Each
such thing is said once.

A mod is a program someone else wrote, running on your PC. As in sm64coopdx, mods get no file, network or system
access from Lua: only the `base`, `math`, `string`, `table`, `coroutine` and `utf8` libraries, without `load`,
`loadfile`, `dofile` and `collectgarbage`. `mod_storage_*` keeps a text file for each mod in `lua-storage`.

## How it differs from sm64coopdx underneath

sm64coopdx is a PC port: its mods read C structs in the port's memory and call its C functions. Here the game is the
console's own, recompiled, with its memory as the console had it. So:

- **A struct** (`MarioState`, `Object`, …) is an address in the console's memory and a table of its fields' offsets,
  generated from the Super Mario 64 decompilation's headers (`tools/gen_lua_api.py`). 48 structs are described.
- **A function** of the game is the recompiled function of that name, called with its arguments where the console's
  calling convention puts them. 1,377 are described; one works if this ROM still has it under the decompilation's name,
  which B3313 kept for most. One B3313 rewrote is `nil` to a mod.
- **A hook** is this program's own code at the entry or the return of a game function, which calls into Lua.
- **sm64coopdx's own functions** (1,987 in its reference) are written here one by one. One that is not written yet does
  nothing and returns 0, `false`, an empty string or `nil`, by what the real one returns, so that a mod which calls it
  goes on.
- **Drawing** is display list commands added to the frame the game sends, not a renderer of the PC port's. Text is
  drawn in one font, B3313 Extended Multiplayer's, as filled rectangles (`tools/gen_lua_font.py`).

## What is here

| | |
|---|---|
| Lua | 5.3.6 (sm64coopdx has 5.3.5), each mod with globals of its own, sm64coopdx's additions to `math` and `table` |
| Events | `HOOK_UPDATE`, `HOOK_BEFORE_MARIO_UPDATE`, `HOOK_MARIO_UPDATE`, `HOOK_BEFORE_SET_MARIO_ACTION` (a returned action is taken, and 1 leaves Mario's action as it is), `HOOK_ON_SET_MARIO_ACTION`, `HOOK_BEFORE_PHYS_STEP` (a returned number is the step's result, in place of the game's step), `HOOK_ALLOW_INTERACT` (false and the game does not interact), `HOOK_ON_INTERACT`, `HOOK_ON_INTERACTIONS`, `HOOK_ON_PLAY_SOUND` (a returned sound is played instead, `NO_SOUND` none), `HOOK_ON_DEATH` (false keeps Mario from his death's warp), `HOOK_ALLOW_HAZARD_SURFACE` (lava floor, quicksand, the two winds), `HOOK_ALLOW_FORCE_WATER_ACTION` (the plunge into water), `HOOK_BEFORE_WARP` (a returned table names another place), `HOOK_ON_LEVEL_INIT`, `HOOK_ON_WARP`, `HOOK_ON_SYNC_VALID`, `HOOK_USE_ACT_SELECT`, `HOOK_ON_OBJECT_LOAD`, `HOOK_ON_OBJECT_UNLOAD`, `HOOK_ON_SET_CAMERA_MODE`, `HOOK_ON_CHANGE_CAMERA_ANGLE`, `HOOK_ON_SCREEN_TRANSITION`, `HOOK_ON_DIALOG` (false stops each of the last four), `HOOK_ON_HUD_RENDER`, `HOOK_ON_HUD_RENDER_BEHIND`, `HOOK_ON_MODS_LOADED` |
| Mario's actions | `allocate_mario_action` and `hook_mario_action`: an action's function is run in place of the game's code for it, for a new action or one of the game's, and its `gravity` function in place of the game's gravity |
| Structs | `gMarioStates[0]`, objects, the camera's `gLakituState`, `gControllers`, `gHudDisplay`, and what their fields lead to; vectors as `.x`, `.y`, `.z`; arrays from 1 |
| Game functions | by name, with vectors given as tables written back after the call |
| Constants | 3,861 of the game's (`ACT_*`, `INPUT_*`, `SOUND_*`, `LEVEL_*`, `MODEL_*`, …) and sm64coopdx's own enums |
| Behaviors | `hook_behavior` beside one of the game's behaviors, in its place, or for a new one; `id_bhv*` and `E_MODEL_*` by sm64coopdx's numbers; `spawn_non_sync_object`, `obj_get_first`, `obj_get_next`, the `…_with_behavior_id` functions, `obj_set_model_extended`, `get_id_from_behavior` |
| Custom object fields | `define_custom_obj_fields`, kept beside the game, as the console's object has no room for them |
| Drawing | `djui_hud_print_text`, `djui_hud_print_outlined_text`, `djui_hud_render_rect`, their interpolated forms (drawn where they are now), `djui_hud_measure_text`, colour with its alpha, `RESOLUTION_N64` and `RESOLUTION_DJUI` (the window's own pixels, for a picture four wide to three high), the fonts as sizes of the one font, `djui_hud_world_pos_to_screen_pos`, and `djui_hud_render_texture` for the game's own HUD pictures in `gTextures` (star, coin, Mario's head, the camera's marks), tinted and at any size |
| Mod menu, chat | `hook_mod_menu_text`, `_button`, `_checkbox`, `_slider`, `_inputbox` and `update_mod_menu_element_*`; `hook_chat_command`; `djui_chat_message_create` and `djui_popup_create` with their colour marks |
| Other players | In an Extended Multiplayer session, `gNetworkPlayers[1]` to `[15]` are the others (`connected`, `name`, level and area), `network_player_connected_count` counts them, and for one in your level and area `gMarioStates[i]` has their place, the way they face, their health and `marioObj`, the object the game draws them with. To read only |
| Other | `mod_storage_*`, `warp_to_level` and its relatives, `hud_get_value`/`hud_set_value`, `hud_hide`/`hud_show`, `get_date_and_time`, `get_dialog_id`, `get_current_fov`, `sins`/`coss`, `is_game_paused`, `get_global_timer`; sm64coopdx's own vector functions (`vec3f_dist`, `vec3f_dif`, … for `vec3f`, `vec3s` and `vec3i`), its angle conversions, `smooth_step`, and the `obj_set_*` helpers for an object's velocity, angles, hitbox and what it is drawn as |

## What is not

- **Anything sent to other players.** `network_is_server()` is true, the sync tables (`gGlobalSyncTable`,
  `gPlayerSyncTable`) are ordinary tables of this game's own, `network_send` sends nothing, and objects spawned
  "synced" are this game's alone. So a mod that changes only what its own player sees or does works beside other
  players, and one that needs every game to agree (a game mode, a shared setting) runs in each game by itself. Sending
  would ride Extended Multiplayer's server and protocol, and has not been started. Of another player a mod is given
  no action, velocity or controller, and nothing while they are in another level or area but where that is.
- **Some events:** `HOOK_ALLOW_PVP_ATTACK` and `HOOK_ON_PVP_ATTACK` (hits between players are Extended
  Multiplayer's), the collision hooks (`HOOK_ON_FIND_FLOOR` and its kin), the drawing hooks on objects and the scene
  (`HOOK_ON_OBJECT_RENDER`, `HOOK_ON_GEO_PROCESS`), `HOOK_ON_PAUSE_EXIT`, `HOOK_ON_CHAT_MESSAGE`,
  `HOOK_OBJECT_SET_MODEL`, `HOOK_CHARACTER_SOUND`, the lava wall of `HOOK_ALLOW_HAZARD_SURFACE` and the way out of
  the water of `HOOK_ALLOW_FORCE_WATER_ACTION`. A mod may register for them; they are not called.
- **In drawing:** textures of a mod's own (`get_texture_info`), tiles of a texture, rotation, lines, scissors, the
  mouse. sm64coopdx's eight fonts are one font here at eight sizes, so text is not exactly as wide as there.
- **Sounds from files** (`audio_stream_*`, `audio_sample_*`), the sky, fog and lighting functions, and the camera's
  settings of the PC port (`camera_config_*`, `rom_hack_cam_*`).
- **DynOS content,** and this will stay so: custom models, levels, textures, behaviors from `.bhv` files, and
  characters are the PC port's own systems. A mod's `actors`, `data`, `levels`, `sound` and `textures` folders are not
  read, so mods that are mostly content (character packs, level hacks such as Star Road) do not work.
- **B3313's own additions** to the game's structs and objects are not named: the tables are vanilla's.

Where it differs in small ways: `HOOK_ALLOW_HAZARD_SURFACE` is asked whenever the game looks for the hazard, not only
when Mario is on such a floor; `HOOK_ON_HUD_RENDER` is called as the frame's picture is finished, over everything, also
at the game's menus; another player's name is as Extended Multiplayer's list has it, which may have their health or
the session's timer after it.

## What it was tested with

On one PC, while a script played the game from the title screen into the first level, in all three versions unless
said otherwise:

- A test mod read Mario's position, velocity, health, action and floor as he moved, got level and action events, called
  `find_floor_height`, `atan2s`, `set_mario_action`, `play_sound` and `vec3f_copy` with right results, made Mario triple
  jump, and saved to and read from `mod_storage` (A2AE).
- A Lua behavior was spawned, had its init once and its loop every frame, counted in a custom field, and was deleted;
  a goomba's behavior was replaced; a coin's was watched beside the game's own (A2AE).
- `HOOK_ALLOW_INTERACT` kept Mario from a coin spawned on him; `HOOK_BEFORE_SET_MARIO_ACTION` cancelled jumps; a new
  action from `allocate_mario_action` held Mario for its 90 frames and gave way to the game's freefall (A2AE and 1.0.2
  hotfix 3). An action's `gravity` function was called each frame of the action and lifted Mario.
- Drawing, looked at in pictures of the window: text at three sizes and outlined, rectangles with alpha, both
  resolutions, the star, the coin at twice its size, Mario's head and a tinted star, and a mark placed on Mario by
  `djui_hud_world_pos_to_screen_pos`. `hud_hide` took the game's HUD away (seen in A2AE).
- The list on F2, with keys sent to the window: a button, a checkbox, a slider and an inputbox each called its function
  with its index and value, `update_mod_menu_element_name` renamed a row, a command typed with its text was run, and a
  command that returned false was answered in the chat (A2AE).
- `HOOK_ON_OBJECT_LOAD` and `_UNLOAD`, `HOOK_ON_SET_CAMERA_MODE`, `HOOK_ON_SCREEN_TRANSITION`, `HOOK_ON_DIALOG`,
  `HOOK_USE_ACT_SELECT` were called; `warp_restart_level` restarted the level and `HOOK_BEFORE_WARP` was told of it.
  `HOOK_ALLOW_HAZARD_SURFACE` was asked of quicksand and the winds, and quicksand refused each time (A2AE).
- In a session of Extended Multiplayer with three simulated players (A2AE): a mod counted four players, read the
  others' names, level, area and places, and drew a name over one of them.
- sm64coopdx's five shipped mods that are Lua alone (`cheats`, `day-night-cycle`, `faster-swimming`, `hide-and-seek`,
  `personal-starcount-ex`) loaded and ran with no Lua error (A2AE and 1.0.2 with the Unabandoned tweaks). Seen in
  pictures: Hide and Seek's banner and its seeker as metal Mario, Day Night Cycle's clock going, the star counter's
  stars and numbers in place of the game's, and the menus of Cheats and Day Night Cycle in the list, where two cheats
  were switched on. Not checked: that a cheat then does what it says, the swimming, and the day and night's light and
  sky, which are DynOS's and the PC port's.
- With those five mods the program spent 0.15 ms of a frame's 33 in Lua (a debug build; `B3313_LUA_TIMES` in the
  environment prints it).

Not tested: a hook asked about lava or refusing wind, the water's plunge, a dialog, a camera mode or a transition; a `BEFORE_WARP`
that names another place; a list longer than the screen; and a person playing.

A mod can make the game go round for good: Mario's action is run again whenever it gives way to another, and an
action that asks for a change every time, refused every time by `HOOK_BEFORE_SET_MARIO_ACTION`, never ends. After
64 rounds in one frame the frame's actions are ended, and the program says so.

## For this fork's builders

`python tools/gen_lua_api.py` writes `src/lua/generated/api_data.inc` from `lib/sm64`'s headers with clang's front end
for MIPS. `python tools/gen_lua_compat.py <folder>` writes `compat_data.inc` from sm64coopdx's `docs/lua` pages,
downloaded into that folder: names and numbers only, none of its code. `python tools/gen_lua_font.py <font.txt>` writes
`font_data.inc` from B3313 Extended Multiplayer's `TrollEngine/Multiplayer/font.txt` (0BSD). All three outputs are
committed. The runtime is `src/lua/lua_mods.cpp`, with what mods draw in `lua_draw.cpp` and the list, the chat and the
keyboard in `lua_overlay.cpp`; Lua itself is in `third_party/lua` (MIT).

Other players are read from where Extended Multiplayer's game code keeps them (its `Multiplayer/mailbox.h` and
`puppet.c`), at the places of its mailbox version 25: `lua_mods.cpp` has them under "The other players". A change to
that layout needs them changed here, and until then a mod sees nobody, as the version is checked.
