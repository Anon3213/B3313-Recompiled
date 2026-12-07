# Lua mods

B3313 Recompiled can run mods written in Lua for [sm64coopdx](https://github.com/coop-deluxe/sm64coopdx)'s
[Lua API](https://github.com/coop-deluxe/sm64coopdx/blob/main/docs/lua/lua.md). This page says how, and how much of the
API is here. It is a first stage: it runs on your own game only, and nothing a mod does is sent to other players yet.

**Not in a release yet.** This is on the `lua-mods` branch.

## Using it

Make a folder named `lua-mods` beside the program and put mods in it, laid out as sm64coopdx lays them out: a single
`.lua` file, or a folder with a `main.lua` in it (every `.lua` file at the folder's top is run, in alphabetical order).
With no `lua-mods` folder, or an empty one, the program starts no Lua at all. `B3313_LUA_MODS` names another folder.

What mods print, and anything of the API a mod uses that is not here, is written to the program's output with `lua:`
before it. Each such thing is said once.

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

## What is here

| | |
|---|---|
| Lua | 5.3.6 (sm64coopdx has 5.3.5), each mod with globals of its own, sm64coopdx's additions to `math` and `table` |
| Events | `HOOK_UPDATE`, `HOOK_BEFORE_MARIO_UPDATE`, `HOOK_MARIO_UPDATE`, `HOOK_BEFORE_SET_MARIO_ACTION` (a returned action is taken, and 1 leaves Mario's action as it is), `HOOK_ON_SET_MARIO_ACTION`, `HOOK_BEFORE_PHYS_STEP` (a returned number is the step's result, in place of the game's step), `HOOK_ALLOW_INTERACT` (false and the game does not interact), `HOOK_ON_INTERACT`, `HOOK_ON_INTERACTIONS`, `HOOK_ON_PLAY_SOUND` (a returned sound is played instead, `NO_SOUND` none), `HOOK_ON_DEATH` (false keeps Mario from his death's warp), `HOOK_ON_LEVEL_INIT`, `HOOK_ON_WARP`, `HOOK_ON_SYNC_VALID`, `HOOK_ON_HUD_RENDER`, `HOOK_ON_HUD_RENDER_BEHIND`, `HOOK_ON_MODS_LOADED` |
| Mario's actions | `allocate_mario_action` and `hook_mario_action`: an action's function is run in place of the game's code for it, for a new action or one of the game's (the `gravity` function is not called) |
| Structs | `gMarioStates[0]`, objects, the camera's `gLakituState`, `gControllers`, `gHudDisplay`, and what their fields lead to; vectors as `.x`, `.y`, `.z`; arrays from 1 |
| Game functions | by name, with vectors given as tables written back after the call |
| Constants | 3,861 of the game's (`ACT_*`, `INPUT_*`, `SOUND_*`, `LEVEL_*`, `MODEL_*`, …) and sm64coopdx's own enums |
| Behaviors | `hook_behavior` beside one of the game's behaviors, in its place, or for a new one; `id_bhv*` and `E_MODEL_*` by sm64coopdx's numbers; `spawn_non_sync_object`, `obj_get_first`, `obj_get_next`, the `…_with_behavior_id` functions, `obj_set_model_extended`, `get_id_from_behavior` |
| Custom object fields | `define_custom_obj_fields`, kept beside the game, as the console's object has no room for them |
| Other | `mod_storage_*`, `warp_to_level` and its relatives, `hud_get_value`/`hud_set_value`, `get_date_and_time`, `sins`/`coss`, `is_game_paused`, `get_global_timer` |
| Drawing | `djui_hud_print_text` only, through the game's own HUD text (capitals and digits); colours, fonts, rectangles and textures are taken and not drawn |

## What is not

- **Other players.** `gMarioStates[1]` to `[15]` are Marios of zeros, `gNetworkPlayers[0]` alone is connected,
  `network_is_server()` is true, and the sync tables are ordinary tables of this game's own. Extended Multiplayer's
  other players are not yet shown to mods, and nothing is sent.
- **Some of the events that stop or change what the game does:** `HOOK_ALLOW_PVP_ATTACK` (there are no other
  Marios), `HOOK_ALLOW_HAZARD_SURFACE`, `HOOK_ALLOW_FORCE_WATER_ACTION`, the collision hooks
  (`HOOK_ON_FIND_FLOOR` and its kin), the camera's, the dialogs'. A mod may register for them; they are not called.
  Each needs the game function it belongs to found and hooked, as the ones above were.
- **Chat commands and the mod menu:** `hook_chat_command` and `hook_mod_menu_*` register nothing yet.
- **sm64coopdx's own drawing (DJUI)** beyond the text above, and its sounds from files (`audio_stream_*`,
  `audio_sample_*`).
- **DynOS content,** and this will stay so: custom models, levels, textures, behaviors from `.bhv` files, and
  characters are the PC port's own systems. A mod's `actors`, `data`, `levels`, `sound` and `textures` folders are not
  read, so mods that are mostly content (character packs, level hacks such as Star Road) do not work.
- **B3313's own additions** to the game's structs and objects are not named: the tables are vanilla's.

## What it was tested with

On one PC, in the A2AE version, while a script played the game from the title screen into the castle grounds:

- A test mod read Mario's position, velocity, health, action and floor as he moved, got level and action events, called
  `find_floor_height`, `atan2s`, `set_mario_action`, `play_sound` and `vec3f_copy` with right results, made Mario triple
  jump, and saved to and read from `mod_storage`.
- A Lua behavior was spawned, had its init once and its loop every frame, counted in a custom field, and was deleted;
  a goomba's behavior was replaced; a coin's was watched beside the game's own.
- `HOOK_ALLOW_INTERACT` kept Mario from a coin spawned on him (20 interactions refused, the coin still there, none
  counted); `HOOK_BEFORE_SET_MARIO_ACTION` cancelled 384 jumps; a new action from `allocate_mario_action` held Mario
  for its 90 frames, lifted him as its function said, and gave way to the game's freefall. The same in 1.0.2
  hotfix 3. `HOOK_ON_PLAY_SOUND` was called; a sound replaced or silenced was not listened for.
- sm64coopdx's five shipped mods that are Lua alone (`cheats`, `day-night-cycle`, `faster-swimming`, `hide-and-seek`,
  `personal-starcount-ex`) loaded and ran 70 seconds with no Lua error. That they *do* what they are for was not
  checked: cheats are switched from the mod menu, hide-and-seek needs other players, the star counter and the day and
  night draw with DJUI and DynOS, none of which is here.

Not tested: 1.0.2 with the Unabandoned tweaks, a session with Extended Multiplayer, and a person playing.

A mod can make the game go round for good: Mario's action is run again whenever it gives way to another, and an
action that asks for a change every time, refused every time by `HOOK_BEFORE_SET_MARIO_ACTION`, never ends. After
64 rounds in one frame the frame's actions are ended, and the program says so.

## For this fork's builders

`python tools/gen_lua_api.py` writes `src/lua/generated/api_data.inc` from `lib/sm64`'s headers with clang's front end
for MIPS. `python tools/gen_lua_compat.py <folder>` writes `compat_data.inc` from sm64coopdx's `docs/lua` pages,
downloaded into that folder: names and numbers only, none of its code. Both outputs are committed. The runtime is
`src/lua/lua_mods.cpp`; Lua itself is in `third_party/lua` (MIT).
