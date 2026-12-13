# Lua mods

B3313 Recompiled can run mods written in Lua for [sm64coopdx](https://github.com/coop-deluxe/sm64coopdx)'s
[Lua API](https://github.com/coop-deluxe/sm64coopdx/blob/main/docs/lua/lua.md). This page says how, and how much of the
API is here. Mods run on your own game: in an Extended Multiplayer session a mod sees the other players, and its sync
tables and its messages (`network_send`) are shared with the other players' games that run the same mod, as long as
Extended Multiplayer started this game (its next release, 0.7.0, and later); nothing else a mod does is sent to them.

Releases since 0.3.0 have it. Whoever you play with needs nothing for it: they may play in the emulator, in this
program without mods, or with mods of their own.

## Using it

Make a folder named `lua-mods` beside the program (Extended Multiplayer's panel has a **Mods…** button on its Play page
that makes it and opens it) and put mods in it, laid out as sm64coopdx lays them out: a single
`.lua` file, or a folder with a `main.lua` in it. With no mod in that folder the program starts no Lua and puts none of
this layer's hooks in the game. `B3313_LUA_MODS` names another folder.

**The menu.** With the game paused, **L** opens the mods menu over it (sm64coopdx has R for its own, which
B3313's pause screen uses); **F2** opens it wherever the game is. It is drawn by the program's own menus, in the look of
the game's pause screen, its titles in the game's own HUD letters and its switches marked with the game's star (both
read from the game as the menu opens). The pause screen says how to open it, "L MODS" in the same letters. The
settings' Graphics tab has two other looks for it, under **Mods Menu**: **Recompiled**, in the navy and blue of the
program's own menus, and **B3313**, its colours drained and the HUD's letters in greys. It has three tabs:

- **Mods**: the mods there are, each with a switch, which is kept (`disabled.txt` in the mods folder) and applies the
  next time the game starts, and marks of what became of it: "Not run" for one that shares an `incompatible` tag with
  a mod before it (the two do not both run, as in sm64coopdx: switching it on switches the other off, and says so),
  "Stopped" for one stopped for safety (below), "Partial" for one that uses what is not here (a function not written
  yet, an event nothing here calls, DynOS folders, sound files or `.luac` files, from its files before it runs and from
  what it calls as it does), and "Slow" for one whose functions take 2 ms of a frame or more. Beside the list are the
  chosen mod's details: its category and description, why it was stopped or not run, the first few things it uses that
  are not here (all of them are in the log), its own menu (what sm64coopdx shows in its pause panel's mod menu), and
  what it cost over the last second (thirty frames): the time a frame spent in its functions on average, leaving out
  the time of other mods' functions it called, its slowest frame, and Lua's memory it made and holds;
- **Commands**: a line to type a chat command in, and the commands mods have;
- **Log**: what mods printed and where their scripts failed.

The stick, the D-pad or the arrow keys move, and go on moving while held: up and down within a column, right into the
chosen mod's details and left back to the list, up from the top to the tabs. The shoulder buttons change tabs too. A,
Enter or Space chooses: it switches a mod, presses a mod's button, switches a checkbox, and takes a slider, which Left
and Right then change until A or B lets it go. B goes back to the list from a mod's details, and closes the menu from
the list. Escape, Start or F2 closes it. A command chosen with the controller is run as it is; chosen with the keyboard
or the mouse, it is put in the line, where what follows its name is typed before Enter. With the mouse, a click does
what A does, and a click on a slider's bar sets it there. The bottom of the menu shows the buttons or keys of
whichever was used last. While the menu is open the game reads its controller as untouched, and Escape and the
controller's Back close it instead of opening the settings. Typing takes text as the keyboard's own layout gives it.
With Extended Multiplayer its own keys still work while the menu is open: T and / open its chat, so there a command's
name is better chosen than typed.

**What mods say.** A line a mod says in the chat is shown at the lower left for ten seconds, and a popup at the upper
right for six, each on the black of the game's dialog boxes, a popup with the game's star before it. When a mod's script fails, `'<the mod>' has script errors!` is shown at the top for five seconds, as in
sm64coopdx, and the fault is in the menu's log as `<the mod> (<what it was running>): <the fault>`. The mod is the one
whose code raised the fault, found on Lua's stack as it is raised (so a mod calling another's function that fails
does not take the blame), or for a call that ran out of memory, the mod whose call it was. All of it is also in
`log.txt` in the mods folder, written anew each time the game starts, and in the program's output with `lua:` before
it. A fault, or a part of the API a mod uses that is not here, is said once.

**After a crash.** A mod can stop the whole game, for example by writing a pointer that the game then follows to
nowhere, and one that does so as the game starts would stop it at every start. So, as Don't Starve Together does,
while mods run a file `game-running.txt` is in the mods folder, taken away when the game closes or has played a minute.
A start that finds it runs no mod that time, says so in the chat and the log, and shows every mod "not run" in the
list, with why; the start after runs the mods switched on again. On Windows a crash while a mod's function runs is
written into that file whenever it comes, so the next start also says which mod and what it ran
(`while <the mod> ran HOOK_UPDATE`), and that mod's row says to switch it off if the game stops again.

**A server's mods.** An Extended Multiplayer server may offer Lua mods to the players who lack them, and its panel
asks which to take as the game joins. Those taken are named to the game by `B3313_SESSION_MODS`, the folder of the
panel's cache, and `B3313_SESSION_MOD_LIST`, `<sha256>:<id>|…`. Each is one file there, `<sha256>.mod`, which holds the
mod's Lua files and nothing else, at most 1 MB, and at most 32 mods are taken. The game reads it whole, checks it against
its SHA-256, and runs it from memory: nothing of it is unpacked, and its files, `require` and the hash a session shares
it by are read as a folder mod's are from the disk, so it runs as the same mod would from `lua-mods`. It runs for that
start alone, in place of a mod of yours with the same id, and a mod of yours that shares an `incompatible` tag with it
gives way to it. Its `mod_storage_*` file is kept in `lua-storage/server`, apart from your own mod's of that name. The
list marks it "Server's" and refuses its switch, as whether it runs is chosen as the game joins. One named that does
not run, as one whose file is not what its hash says, is said in the log with why.

**Safety.** A mod is a program someone else wrote, running on your PC. As in sm64coopdx, mods get no file, network or
system access from Lua: only the `base`, `math`, `string`, `table`, `coroutine` and `utf8` libraries, without `load`,
`loadfile`, `dofile` and `collectgarbage`. `mod_storage_*` keeps a text file for each mod in `lua-storage`. Unlike
sm64coopdx, a mod cannot hold the game still or take the PC's memory, nor change for other mods what Lua gives them:

- **Time.** A call into the mods that runs for five seconds is ended, whatever the mod catches errors with (`pcall`,
  `xpcall`, a coroutine), and a pattern that backtracks for ever is ended the same way. The mod whose code was running
  is stopped: none of its functions (hooks, behaviors, actions, commands, menu) runs again until the game starts again.
  A mod whose call it was, if another, is stopped too. So a mod that loops for good costs you five seconds and not the
  game.
- **Memory.** All mods together may hold 512 MB. A call that asks for more fails. If Lua still holds more than half
  of that after a full collection, the mod holding the most is stopped and its globals let go.
- **Finalizers.** `setmetatable` refuses a metatable with `__gc`: Lua runs a finalizer where nothing could end it.
- **What mods share.** `string.format = f` or `_G.print = f` is refused: Lua's functions in its libraries, and the
  globals Lua and this program give, are the same for every mod. A mod may still add names to the libraries
  (`string.split`, as sm64coopdx's mods do) and to `_G`, and `print = f` changes `print` for that mod alone. The
  string metatable cannot be had or changed, and `string.dump` is not there.

A stopped mod is said in the chat and the log, `'<the mod>' was stopped` is shown at the top for five seconds where
a failed script's notice is, and the menu shows it stopped, with why.

## How it differs from sm64coopdx underneath

sm64coopdx is a PC port: its mods read C structs in the port's memory and call its C functions. Here the game is the
console's own, recompiled, with its memory as the console had it. So:

- **A struct** (`MarioState`, `Object`, …) is an address in the console's memory and a table of its fields' offsets,
  generated from the Super Mario 64 decompilation's headers (`tools/gen_lua_api.py`). 48 structs are described. As in
  sm64coopdx there is one Lua value for a struct however often it is read, so a struct can be a key of a mod's table.
- **A function** of the game is the recompiled function of that name, called with its arguments where the console's
  calling convention puts them. 1,377 are described; one works if this ROM still has it under the decompilation's name,
  which B3313 kept for most. One B3313 rewrote is `nil` to a mod. sm64coopdx's own C functions return when they are
  given a `nil` for a struct; the console's read through it, which stops the game, so here a game function given no
  struct where it takes one is not called, and the log says so.
- **A hook** is this program's own code at the entry or the return of a game function, which calls into Lua.
- **sm64coopdx's own functions** (1,987 in its reference) are written here one by one. One that is not written yet does
  nothing and returns 0, `false`, an empty string or `nil`, by what the real one returns, so that a mod which calls it
  goes on.
- **Drawing** is display list commands added to the frame the game sends, not a renderer of the PC port's. Text in the
  HUD's fonts is drawn with the game's own HUD pictures of its digits, letters, star, coin, times sign and quotes, as
  sm64coopdx draws `FONT_HUD`, so a version's own HUD art shows; a character the game has no picture of (the US game has
  no J, Q, V, X or Z) and every other font are in one font, B3313 Extended Multiplayer's, at sm64coopdx's fonts'
  sizes: where the font's pixel is a whole number of the game's its strokes are rectangles, and text of any other size
  is drawn as a picture of it made at the window's resolution (the console draws no rectangle thinner than its own
  pixels reliably).

## What is here

| | |
|---|---|
| Lua | 5.3.6 (sm64coopdx has 5.3.5), each mod with globals of its own and `_G` the table all mods share (`_G.charSelect = …`, read by another mod as `charSelect`), a mod's files run in sm64coopdx's order (by name, `main.lua` in its place), `require` for the files in a mod's folders, sm64coopdx's additions to `math` and `table` |
| Mods | loaded in sm64coopdx's order (by name, colour marks left out, byte by byte); the header as sm64coopdx reads it (the `--` lines at the top; `name`, `description`, `incompatible`, `category`, `pausable`, `ignore-script-warnings`, the first of each); `gActiveMods` (from 0, the mods that run, sm64coopdx's fields to read, `basePath` empty), `get_active_mod`, `get_mod_files` |
| Versions | `SM64COOPDX_VERSION` (`"v1.5.1"`, the version this layer follows), `VERSION_TEXT`, `VERSION_NUMBER`, `MINOR_VERSION_NUMBER`; and for mods written for B3313, `B3313_RECOMPILED_VERSION` and `B3313_GAME` (`"a2ae"`, `"v102h3"` or `"v102h3ua"`, as their levels differ) |
| Events | `HOOK_UPDATE`, `HOOK_BEFORE_MARIO_UPDATE`, `HOOK_MARIO_UPDATE`, `HOOK_BEFORE_SET_MARIO_ACTION` (a returned action is taken, and 1 leaves Mario's action as it is), `HOOK_ON_SET_MARIO_ACTION`, `HOOK_BEFORE_PHYS_STEP` (a returned number is the step's result, in place of the game's step), `HOOK_ALLOW_INTERACT` (false and the game does not interact), `HOOK_ON_INTERACT`, `HOOK_ON_INTERACTIONS`, `HOOK_ON_PLAY_SOUND` (a returned sound is played instead, `NO_SOUND` none), `HOOK_ON_DEATH` (false keeps Mario from his death's warp), `HOOK_ALLOW_HAZARD_SURFACE` (lava floor, quicksand, the winds), `HOOK_ALLOW_FORCE_WATER_ACTION` (the plunge into water), `HOOK_BEFORE_WARP` (a returned table names another place), `HOOK_ON_LEVEL_INIT`, `HOOK_ON_WARP`, `HOOK_ON_SYNC_VALID`, `HOOK_USE_ACT_SELECT`, `HOOK_ON_OBJECT_LOAD`, `HOOK_ON_OBJECT_UNLOAD`, `HOOK_ON_SET_CAMERA_MODE`, `HOOK_ON_CHANGE_CAMERA_ANGLE`, `HOOK_ON_SCREEN_TRANSITION`, `HOOK_ON_DIALOG` (false stops each of the last four), `HOOK_ON_HUD_RENDER`, `HOOK_ON_HUD_RENDER_BEHIND`, `HOOK_ON_MODS_LOADED`; in a session that shares the mod, `HOOK_ON_PLAYER_CONNECTED`, `HOOK_ON_PLAYER_DISCONNECTED`, `HOOK_JOINED_GAME` and `HOOK_ON_PACKET_RECEIVE`. Where several mods answer one event, the answer taken is sm64coopdx's: the last of the right kind for most, the first for `BEFORE_PHYS_STEP`, `ON_PLAY_SOUND`, `BEFORE_WARP` and `USE_ACT_SELECT` |
| Mario's actions | `allocate_mario_action` and `hook_mario_action`: an action's function is run in place of the game's code for it, after the game's own checks for the action's group (into water, squished, quicksand), and its `gravity` function in place of the game's gravity. Several mods' functions for one action are asked in turn, and one that returns -1 leaves the frame to the next, or to the game |
| Structs | `gMarioStates[0]`, objects, the camera's `gLakituState`, `gControllers`, `gHudDisplay`, `gGlobalSoundSource`, and what their fields lead to; vectors as `.x`, `.y`, `.z`; arrays from 1. A surface (`m.floor`, `m.wall`) has sm64coopdx's fields, `normal` among them, in A2AE's layout and in 1.0.2's |
| Game functions | by name. A vector may be a table, which is written back after the call and is what the game's vector functions return; the game may keep it past the call, as `play_sound` does |
| Constants | 3,861 of the game's (`ACT_*`, `INPUT_*`, `SOUND_*`, `LEVEL_*`, `MODEL_*`, …) and sm64coopdx's own enums |
| Behaviors | `hook_behavior` beside one of the game's behaviors, in its place, or for a new one; `id_bhv*` and `E_MODEL_*` by sm64coopdx's numbers; `spawn_non_sync_object`, `obj_get_first`, `obj_get_next`, the `…_with_behavior_id` functions, `obj_set_model_extended`, `get_id_from_behavior` |
| Custom object fields | `define_custom_obj_fields`, kept beside the game, as the console's object has no room for them, and cleared when the game makes a new object where one was |
| Drawing | `djui_hud_print_text`, `djui_hud_print_outlined_text`, `djui_hud_render_rect`, their interpolated forms (drawn where they are now), `djui_hud_measure_text`, `djui_hud_set_text_alignment`, colour with its alpha, colour marks and line ends in text, `RESOLUTION_N64` and `RESOLUTION_DJUI` (sm64coopdx's units, for a picture four wide to three high), the fonts at sm64coopdx's sizes with the HUD fonts in the game's own HUD pictures, `djui_hud_world_pos_to_screen_pos`, and `djui_hud_render_texture` for the game's own HUD pictures in `gTextures`, tinted and at any size. What a mod sets for its drawing is put back before the next mod's function draws |
| Mod menu, chat | `hook_mod_menu_text`, `_button`, `_checkbox`, `_slider`, `_inputbox` and `update_mod_menu_element_*`, with sm64coopdx's numbering of the elements; `hook_chat_command`; `djui_chat_message_create` and `djui_popup_create` with their colour marks |
| Sync tables | `gGlobalSyncTable` and `gPlayerSyncTable`, each mod's own as in sm64coopdx: the values they take, nested tables, and `hook_on_sync_table_change`, whose function is called when a field is given another value. In an Extended Multiplayer session they are shared with the games that run the same mod by the same files: the session's server keeps them and puts every change in one order, so every game holds the same values; a game sees its own write at once, and the server's value once the server has it. `network_is_server()` is the game the server names for the mod (alone, always yours), and `HOOK_JOINED_GAME` and `HOOK_ON_SYNC_VALID` are called once the session's tables have taken the place of your own. A mod's tables hold 128 KB at most, as the server keeps no more: a write past that is not set, and said once |
| Messages | `network_send` and `network_send_to` send a table of strings, numbers and booleans (1 KB at most) to the other games in the session that run the mod, or to one, as `HOOK_ON_PACKET_RECEIVE`'s table there. A reliable one arrives once and in its order, and the game it reaches has by then every sync table write the mod made before sending it; one not reliable may be lost. Alone, and until `HOOK_ON_SYNC_VALID`, they go nowhere. A mod sending reliably faster than the others take it is refused past 16 KB waiting, said in the log |
| Other players | In an Extended Multiplayer session, `gNetworkPlayers[1]` to `[15]` are the others (`connected`, `name`, level and area), `network_player_connected_count` counts them, and for one in your level and area `gMarioStates[i]` has their place, the way they face, their health and `marioObj`, the object the game draws them with; once a mod is shared, also their action and the last one (a mod's own action by the number this game gave it), the action's argument, state and timer, `flags`, `input`, `intendedYaw`, `invincTimer`, `vel` and `forwardVel`, as their game said them at most a tenth of a second before. To read only. Once a mod's tables are the session's, it sees only the players whose games run it too: any other is not `connected` to it, not counted, and its `gMarioStates[i]` is empty. Before then (alone, joining, or with no link to the session) it sees everyone in the session |
| Other | `mod_storage_*`, `warp_to_level` and its relatives, `hud_get_value`/`hud_set_value`, `hud_hide`/`hud_show`, `get_date_and_time`, `get_dialog_id`, `get_current_fov`, `sins`/`coss`, `is_game_paused`, `get_global_timer`; sm64coopdx's own vector functions (`vec3f_dist`, `vec3f_dif`, … for `vec3f`, `vec3s` and `vec3i`), its angle conversions, `smooth_step`, and the `obj_set_*` helpers for an object's velocity, angles, hitbox and what it is drawn as |

## What is not

- **Objects shared between games.** Objects spawned "synced" are this game's alone, and `network_init_object` and
  `network_send_object` do nothing. Of another player a mod is given no action, velocity or controller, and nothing while they are in another
  level or area but where that is.
- **Some events:** `HOOK_ALLOW_PVP_ATTACK` and `HOOK_ON_PVP_ATTACK` (hits between players are Extended
  Multiplayer's), the collision hooks (`HOOK_ON_FIND_FLOOR` and its kin), the drawing hooks on objects and the scene
  (`HOOK_ON_OBJECT_RENDER`, `HOOK_ON_GEO_PROCESS`), `HOOK_ON_PAUSE_EXIT`, `HOOK_ON_CHAT_MESSAGE`,
  `HOOK_OBJECT_SET_MODEL`, `HOOK_CHARACTER_SOUND`, the lava wall of `HOOK_ALLOW_HAZARD_SURFACE` and the way out of
  the water of `HOOK_ALLOW_FORCE_WATER_ACTION`. A mod may register for them; they are not called.
- **Of `hook_mario_action`:** its third argument, what an action does to what Mario touches.
- **In drawing:** textures of a mod's own (`get_texture_info`), tiles of a texture, rotation, lines, scissors, the
  mouse. sm64coopdx's fonts but the HUD's are one font here, so a line is about as wide as there and not exactly.
- **Sounds from files** (`audio_stream_*`, `audio_sample_*`), the sky, fog and lighting functions, and the camera's
  settings of the PC port (`camera_config_*`, `rom_hack_cam_*`).
- **DynOS content,** and this will stay so: custom models, levels, textures, behaviors from `.bhv` files, and
  characters are the PC port's own systems. A mod's `actors`, `data`, `levels`, `sound` and `textures` folders are not
  read, so mods that are mostly content (character packs, level hacks such as Star Road) do not work. Compiled Lua
  (`.luac`) is not run. The list marks such a mod "partial".
- **B3313's own additions** to the game's structs and objects are not named: the tables are vanilla's, but for a
  surface's.

Where it differs in small ways: `HOOK_ON_HUD_RENDER` is also called at the game's menus; another player's name is as
Extended Multiplayer's list has it, which may have their health or the session's timer after it; a chat command that
does not return true is answered with what the mod says of the command, where sm64coopdx says it does not know it; an
inputbox tells its mod when Enter is pressed, not at each letter; a game function given a `nil` pointer that is not to
a struct (a bare `void *`) is still called; of two mods switched on that share an `incompatible` tag (in `disabled.txt`
by hand), the first in load order runs, where sm64coopdx would not let both be on; `pausable` and
`ignore-script-warnings` are read and told in `gActiveMods`, and change nothing, as this game pauses with any mod and
gives no script warnings.

## What it was tested with

On one PC, while a script played the game from the title screen into the first level, in all three versions unless
said otherwise. Pictures are of the window, 640 by 480 unless said.

- A test mod read Mario's position, velocity, health, action and floor as he moved, got level and action events, called
  `find_floor_height`, `atan2s`, `set_mario_action`, `play_sound` and `vec3f_copy` with right results, made Mario triple
  jump, and saved to and read from `mod_storage` (A2AE, before the changes below).
- A Lua behavior was spawned, had its init once and its loop every frame, counted in a custom field, and was deleted;
  a goomba's behavior was replaced; a coin's was watched beside the game's own (A2AE, before the changes below).
- `HOOK_ALLOW_INTERACT` kept Mario from a coin spawned on him; `HOOK_BEFORE_SET_MARIO_ACTION` cancelled jumps; a new
  action from `allocate_mario_action` held Mario for its 90 frames and gave way to the game's freefall (A2AE). An
  action's `gravity` function was called each frame of the action and lifted Mario.
- What a mod should be able to rely on: a mod's files ran in order and `require` found a file in a folder, the file
  beside it, gave the same table twice and `nil` for a file that is not there; hooking an event this program does not
  know left the mod running; a sync table's hook was called with the old and new value for a change and not for the
  same value again, a nested table worked and a function was refused; Mario's object was one key of a table over 400
  frames; `m.floor.normal` was (0, 1, 0) on flat ground; `set_mario_action(nil, …)` and `obj_mark_for_deletion(nil)`
  were not called and the game went on; `vec3f_copy` gave back its table; `play_sound` with a table and with
  `gGlobalSoundSource` played (the first stopped the game before this was fixed); a function that failed was reported
  with its mod's name; a function that looped for good was stopped after five seconds and the game went on (the
  whole mod is stopped since the modding base, below).
- Drawing, looked at in pictures: text at several sizes in both resolutions (also in a window 1280 by 960), outlined,
  centred, in two lines with a colour mark, rectangles with alpha, the HUD font's star and coin, the star, the coin
  at twice its size, Mario's head and a tinted star, and a mark placed on Mario by `djui_hud_world_pos_to_screen_pos`.
  `hud_hide` took the game's HUD away (A2AE). A popup and the notice of a failed script were shown.
- The list, with a scripted controller: opened with L on the pause screen, a button, a checkbox and a slider each
  called its function with its number and value, a command was run from the commands' page, and the mods' page and the
  log were opened and left with B (A2AE). And with keys sent to the window: the same, an inputbox, a row renamed by
  `update_mod_menu_element_name`, a command typed with its text, and one that returned false answered in the chat
  (A2AE).
- `HOOK_ON_OBJECT_LOAD` and `_UNLOAD`, `HOOK_ON_SET_CAMERA_MODE`, `HOOK_ON_SCREEN_TRANSITION`, `HOOK_ON_DIALOG` and
  `HOOK_USE_ACT_SELECT` were called; `warp_restart_level` restarted the level and `HOOK_BEFORE_WARP` was told of it.
  `HOOK_ALLOW_HAZARD_SURFACE` was not asked on plain ground.
- In a session of Extended Multiplayer with three simulated players (A2AE): a mod counted four players, read the
  others' names, level, area, places and health, and drew a name over one of them.
- Two games in one session, each started by its bridge (A2AE): a probe mod's
  global field, a nested table's field and each player's own field reached the other game, the hook on a field was
  called in both, the second game was told the first as connected and then disconnected, and when the first left the
  second became `network_is_server()` and went on from the value the first had left. Each game's hash of each mod's
  tables at each number it applied (`B3313_SYNC_CHECK`) was the same in both, 2,375 and 1,120 times in two runs, with
  Day Night Cycle writing its clock every frame and Hide and Seek beside it. Messages, in two runs more: every reliable
  one came, in order, with the sender's write made before it already there; every one sent to one player reached
  them; strings, a float, a boolean and an integer came as they were sent; and after a fix to the bridge, every one
  sent not reliably came too, both ways. A mod only the first game ran saw no other player, while the probe both ran
  saw the other game's.
- sm64coopdx's five shipped mods that are Lua alone (`cheats`, `day-night-cycle`, `faster-swimming`, `hide-and-seek`,
  `personal-starcount-ex`) loaded and ran with no Lua error (A2AE and 1.0.2 with the Unabandoned tweaks). Seen in pictures: Hide and Seek's banner and its seeker as metal Mario, Day Night Cycle's
  clock going, the star counter's stars and numbers in place of the game's, and the menus of Cheats and Day Night
  Cycle in the list. Not checked: that a cheat does what it says, the swimming, and the day and night's light and
  sky, which are DynOS's and the PC port's. Since the tags are kept, Hide and Seek and Personal Star Counter, both
  `incompatible: gamemode`, do not run together, as in sm64coopdx; with that and the seals below, all five ran again
  with no fault, the star counter with Hide and Seek switched off (A2AE).
- The modding base (A2AE), by test mods made to break it. Two mods shared an API through `_G`, and a plain global of
  one was not the other's. `gActiveMods` gave each mod's fields, the name with its colour marks, and refused a write;
  `get_mod_files` listed a mod's files by the folder they are under; the versions were told. A mod sharing a tag with
  one before it was not run, a header's second `name` and a field after the header's end were not read, a one-file
  mod named `[CS] …` had the category `cs`, and a folder with dots in its name kept its whole name. In the list (seen
  in pictures, with keys sent to the window): "not run" and "stopped" with why, a mod's category and description, and
  switching on the mod not run, which switched the other off and said so. Each of these was stopped after five seconds
  with the game going on, other mods with it: a loop inside `pcall`, inside a coroutine resumed in a loop, inside
  `xpcall` whose handler loops too, a pattern that backtracks for ever, and a mod calling another's looping function
  (both stopped, the caller with a word for whose function it was). A string of a gigabyte failed its own call and
  stopped nobody; a mod that kept 484 MB was stopped and let go, after which another mod's 200 MB fit. `__gc` was
  refused; replacing `string.format`, `math.floor`, `_G.print` or `_G.hook_event`, by assignment or `rawset`, was
  refused, and adding `string.split` (also as `("x"):split()`) and `_G` names was not; another mod saw none of what
  was refused. A wrong argument to a sealed function was named as Lua names it. The compatibility mods also ran in
  1.0.2 hotfix 3, where `B3313_GAME` was `"v102h3"`.
- Seeing what mods do (A2AE, by test mods, the list seen in pictures with keys sent to the window). A mod spending
  about 2 ms a frame and holding 10 MB showed so beside its name, with its slowest frame under the list, and light
  mods a fraction of a millisecond. A mod calling `network_send` and an unwritten function and hooking
  `HOOK_ON_CHAT_MESSAGE`, and one with an `actors` folder and a `.luac` file, were marked "partial" with those named;
  of sm64coopdx's five, Cheats, Day Night Cycle and Hide and Seek were, for events and functions not here. A fault
  raised with a table in one mod's function, called from another mod's hook, was the first mod's. A mod that wrote a
  pointer to nowhere into Mario's state and had the game follow it, inside its `HOOK_UPDATE`, crashed the game; the
  next start ran no mod, said "while Crash Test ran HOOK_UPDATE" in the chat, the log and that mod's row, and the start
  after ran both mods again. A game stopped within its first minute with no mod's function running made the next start
  run none too; `game-running.txt` was gone after a minute of play. The safety tests above and the five mods gave the
  same results as before. In 1.0.2 hotfix 3 the same test mods' log said the same.
- The menu in the program's own menus (A2AE and 1.0.2 hotfix 3, seen in pictures, with keys sent to the window): it
  opened with F2 and closed with F2 and Escape, and Escape then opened the settings only once it was closed. A mod's
  button, checkbox and slider (taken with Enter, then changed by the arrows) told the mod their values, and its text
  box gave the mod what was typed after its value. A command typed in the line, and one chosen from the list and
  finished by typing, ran and answered in the chat once the menu had closed. The tabs, the chosen mod's details, its
  marks and the log showed as described, the titles in the game's HUD letters and the switches with its star. Text
  in `FONT_HUD` (Draw Probe's, Day Night Cycle's clock and Personal Star Counter's numbers) showed in the game's own
  HUD pictures, tinted as the mod asked. Each of the three looks, set in `graphics.json`, showed as described; the
  pause screen's line, the chat on the dialog boxes' black, and a popup of two lines with the star showed too.
- With an empty mods folder the game ran with nothing of this layer said or hooked (A2AE).
- Speed, in the development build (optimized): with those five mods the program spends 0.18 ms of a frame's 33 in
  this layer. A test that reads and writes 220,000 fields a frame took 21 ms a frame before the fields were found
  through Lua's own tables and a struct was one Lua value, and 11 ms after. `B3313_LUA_TIMES` in the environment
  prints the time.

Not tested: `HOOK_ALLOW_HAZARD_SURFACE` at a hazard; a hook refusing the water's plunge, a dialog, a camera mode or a
transition; a `BEFORE_WARP` that names another place; two mods answering one event; two mods' functions for one
action, and one that returns -1; a custom action falling into water; the menu with a controller or the mouse (window
messages sent from outside reached it as keys but not as clicks); typing on a keyboard whose layout is not the US one;
the safety tests in the 1.0.2 versions, and there the costs and a crash;
`game-running.txt` taken away when the game is closed (its quit prompt took no input sent from outside, so this was
read in the code: Quit returns from `main`, which runs what takes it away); a crash on Linux, where no mod is named;
and a person playing.

A mod can make the game go round for good: Mario's action is run again whenever it gives way to another, and an
action that asks for a change every time, refused every time by `HOOK_BEFORE_SET_MARIO_ACTION`, never ends. After
64 rounds in one frame the frame's actions are ended, and the program says so.

## For this fork's builders

`python tools/gen_lua_api.py` writes `src/lua/generated/api_data.inc` from `lib/sm64`'s headers with clang's front end
for MIPS. `python tools/gen_lua_compat.py <folder>` writes `compat_data.inc` from sm64coopdx's `docs/lua` pages,
downloaded into that folder: names and numbers only, none of its code. `python tools/gen_lua_font.py <font.txt>` writes
`font_data.inc` from B3313 Extended Multiplayer's `TrollEngine/Multiplayer/font.txt` (0BSD). All three outputs are
committed.

The runtime is `src/lua/lua_mods.cpp` (the Lua state, structs, game calls, hooks, sm64coopdx's functions), a
section to a file in `src/lua/lua_mods/`, which it includes in order as one translation unit, with the mods folder in `lua_modlist.cpp`, what mods draw in `lua_draw.cpp`, and the list, the chat, the notices and the
keyboard in `lua_overlay.cpp`. Lua itself is in `third_party/lua` (MIT), built as C++, so that a Lua error is a C++
exception and runs the destructors of the functions it passes. It has one change, marked in `lstrlib.c`: the pattern
matcher calls `b3313_lua_pattern_check` every 4096 steps, where no hook can run, so that a pattern is ended by the
same five seconds as everything else.

Where this layer matches sm64coopdx it does so by what sm64coopdx's source was read to do (its commit `8cd6e59`, in
December 2026): the order of mods and of a mod's files and `require`, the header's fields, `_G`, `gActiveMods`, how
answers to an event are combined, what an action's
function may return, the mod menu's numbering, the sync tables, the fonts' sizes and `RESOLUTION_DJUI`'s scale, the
times of chat lines, popups and the notice of a failed script. None of its code is here.

Other players are read from where Extended Multiplayer's game code keeps them (its `Multiplayer/mailbox.h` and
`puppet.c`), at the places of its mailbox version 25: `lua_mods/players.inc` has them under "The other players". A change to
that layout needs them changed here, and until then a mod sees nobody, as the version is checked.
