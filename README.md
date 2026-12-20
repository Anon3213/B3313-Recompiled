# B3313 Recompiled

B3313 Recompiled lets you play [B3313 Extended Multiplayer](https://github.com/Anon3213/B3313-Extended-Multiplayer)
as a native Windows program instead of in an emulator. It plays all three versions of B3313 that Extended Multiplayer
plays, and you can join the same sessions as players who use the emulator.

It is optional. The emulator remains the main way to play Extended Multiplayer; this is an alternative for anyone who
wants it.

> **Made with AI.** This fork's code, scripts and documents were written by AI agents (Claude), directed and
> play-tested by a person, as was the upstream project it starts from. None of it is offered to the projects it builds
> on, several of which don't accept AI-written code.

## How it works, in short

The program contains none of the game. Each time you start the game, it reads the game's code out of your own
multiplayer ROM and turns it into native code for your PC, which takes about half a second. Then it runs that code
and draws the game with a modern renderer.

The program is made for particular ROMs: the multiplayer ROMs that Extended Multiplayer's panel builds, one for each
version of B3313. It tells from the ROM which version it is, and refuses any other ROM.

## What you need

- **64-bit Windows** with a graphics driver that supports Vulkan (every current driver does).
- **B3313 Extended Multiplayer's panel**, set up with your own **Super Mario 64 (USA)** ROM and a **B3313 patch**.
  The panel builds the multiplayer ROM from those two.

It plays these multiplayer ROMs, the ones Extended Multiplayer builds since its game code of 6 December 2026, after
0.5.2. The ROMs 0.5.2 builds are older, and this program refuses them. Later versions of Extended Multiplayer build the
same ROMs until their game patches change.

| Version of B3313 | The multiplayer ROM's SHA-256 |
|---|---|
| Unabandoned A2 Anniversary Edition (A2AE) | `955086d9ecbeff09cf7d7f103052e071c49758c1d8d5eeb46d0a17f42d0ce45a` |
| 1.0.2 hotfix 3 | `31d2f005f7e3716779fecf7bb5d9f81239d7bde9a02fb5084942351ea3edc0ca` |
| 1.0.2 hotfix 3 with Unabandoned tweaks | `c02b97afe7fbd111b791f0a1ebeeb162e67b9901daf36f72ebc76ce09a3a2f81` |

## Getting it and playing

### With Extended Multiplayer's panel (the easy way)

This needs a version of Extended Multiplayer newer than 0.5.2; 0.5.2 itself doesn't have it.

1. Open the panel's **Play** page.
2. Next to **Recompiled game**, press **Download**. The panel downloads this release from GitHub, checks that it is
   exactly the right file, unpacks it and chooses it.
3. Press **Join** as usual. The panel starts the recompiled game with your multiplayer ROM instead of the emulator.

To go back to the emulator, press **Use the emulator**. If you built the program yourself, **Choose…** picks it
instead of downloading one.

The panel keeps the downloaded program in `%APPDATA%\B3313 Extended Multiplayer\recomp\`. Extended Multiplayer's
command-line bridge can start it too: `b3313-bridge play --recomp <path to B3313LiveRecompiled.exe>`.

### On its own

You can also run it without the panel, but then it plays by itself, with no multiplayer. To play with others, join
through the panel or the command-line bridge.

1. Download the newest `B3313Recompiled-<version>-windows-x64.zip` from the
   [releases page](https://github.com/Anon3213/B3313-Recompiled/releases) and unzip it. Releases 0.5.0 and 0.6.0 play all three
   versions, each only as the ROM Extended Multiplayer 0.7.1 builds; releases 0.2.0 to 0.4.0 play them only as the ROM
   Extended Multiplayer 0.6.1 and 0.7.0 build. Release 0.1.0 plays A2AE alone,
   and only the ROM Extended Multiplayer 0.5.2 builds.
2. Run `B3313LiveRecompiled.exe` from its folder.
3. Press **Load ROM** and pick your multiplayer ROM. The panel keeps it in
   `%APPDATA%\B3313 Extended Multiplayer\game\`, as `B3313 Extended Multiplayer.z64` for A2AE and under the version's
   name for the others.
4. Press **Play**. The name over it says which version it starts: the program remembers the ROMs you load and offers
   the one you loaded last, so next time you only need that button. To play another version, load its ROM again.

The start screen is the same menu you have in the game, so you can set your controls, display, mods and texture packs
before you play. You can skip it with `B3313LiveRecompiled.exe --rom "<path to the multiplayer ROM>"`, which checks the ROM
and starts its version at once. `--window 1280x960` sets the size of the window it opens.

## Mods

Since release 0.3.0 the program runs mods, written in Lua for
[sm64coopdx](https://github.com/coop-deluxe/sm64coopdx), from a folder named `lua-mods` beside it. In the panel, the
**Mods…** button beside the recompiled game opens that folder. Since release 0.4.0, with Extended Multiplayer 0.7.0 or
newer, a mod's sync tables and messages are shared with the other players' games that run the same mod, and a server can
offer its mods to those who join. Nothing else a mod does is sent to the others, who can play in the emulator or without
mods as before. Mods that need sm64coopdx's own models or levels do not work. [docs/LUA.md](docs/LUA.md) says how to use
them and how much of sm64coopdx's API is here.

## Controls

A controller and the keyboard both work. These are the defaults; change them in the menu under **Options**, **Controls**, and
your changes are kept.

| N64 | Controller (Xbox labels) | Keyboard |
|---|---|---|
| Stick | Left stick | W A S D |
| A (jump) | Y | Space |
| B (attack) | B | Left Shift |
| Z (crouch) | Left trigger | Q |
| L, R | Left and right bumpers | E, R |
| Start | Start | Enter |
| C buttons | Right stick | Arrow keys |
| D-pad | D-pad | I J K L |
| Open the menu | Back (View), or L while paused | Esc, or E while paused |
| Show the players (hold) | D-pad down | Tab |

On a controller, Xbox A, X, the right trigger and the stick clicks are left free in the game.

## Settings

Press Esc, or Back on a controller, to open the menu. Everything is in it, for the mouse, the keyboard and a controller
alike, and the panel at the right says what each setting does. A change counts the moment you make it and stays (there
is no Apply button). **Options** has the controls, the display, the sound, the
texture packs (`.rtz` files), the camera and **Misc**. A setting that can make the game look or play wrong asks before you
first change it, and is marked **(!)** while it is changed; **Reset** puts a list back as it was. Under **Misc**, **Menu Options** has the menu's theme, its scale, its
gradients and whether it stands in the middle (it starts at the left, in the Dark theme), and the key left of 1 opens the **Console** at once. In a session of Extended
Multiplayer newer than 0.7.0 the menu also has your name and colours, the other players, the games, warps, the rules and
the timer, and **Chat and Map** under **Options**. Under **Display**:

- **Framerate** starts at **Original**: the game's own 30 frames a second. **Display** and **Manual** draw extra frames
  in between for smoother motion. Only the text boxes, menus and screen transitions are marked up for that, so some
  things, such as parts of Mario, the sky and snow, may jump between frames. Original also has the least input lag:
  each frame is shown about 3 ms after the game reads the controller, where the frames drawn in between show what
  you press about 15 to 30 ms later.
- **Aspect Ratio** starts at **Expand**, which fills a widescreen window with the 3D world. The game's 2D drawing,
  such as the HUD, stays 4:3 in the middle. **Original** keeps the whole picture 4:3.
- **Hi-res Font** (off by default) smooths the HUD, the power meter and the letters of dialogs and menus, upscaled from
  the game's own pixel art the first time each is drawn.
- **HUD Placement** (16:9 by default) puts the lives at the window's left and the stars, coins, keys, timer and camera
  icon at its right, as far out as it says, when Aspect Ratio is Expand. **Original** keeps them in the 4:3 middle.
- **Level of Detail** (Original by default) draws each model's detailed version from farther away (**High**, four times as
  far) or always (**Highest**). Only drawing changes, but it may show what a level hides on purpose, so it asks first.
  Under Expand, objects at a wide window's sides no longer appear late.
- **Texture Filtering** is **Three-Point**, the N64's own, or **Linear**, a PC's usual and a little softer.
- **Show FPS** and **Show Ping** (off by default) show the game's own frames a second and, in a session, your round
  trip to the server, at the lower left.
- **Copy Frames to RAM** (off by default) copies every frame back into the console's memory, as the N64 does. The game
  doesn't need it; it is there in case something does.
- **Resolution** (Auto by default, the window's own), **MS Anti-Aliasing** (off by default, as in sm64coopdx) and
  **Window Mode** work as you'd expect. F11 or Alt+Enter switches between a window and full screen.

Under **Sound**, **Main Volume** starts at 63% (sm64coopdx's), and **Music Volume** and **Sound Effects Volume** are each a share of the main volume (a level's ambient
sound counts as an effect), **Sound Output** sets the game's own Stereo, Mono or Headset (Original keeps the save
file's), and **Mute in Background** silences the game while its window is not in front. Under
**Controls**, **Rumble Strength** (50% at first) sets how strongly a controller rumbles when Mario is hurt, lands hard, ground-pounds,
collects a star or is near an explosion; 0 turns it off. **Trigger Press Point** (25%) and **Stick Press Point** (50%) set how far
a trigger, or a stick bound to buttons such as the right stick's C buttons, must go to press them, and **Button Glyphs**
pictures the buttons as the controller last used labels them (Xbox, PlayStation or Nintendo), or as you choose.
The lists of binds show the keyboard's (the mouse counts as the keyboard's side) or the controller's, whichever you
used last, and switch as you switch,
unless you pick one under **Device**. Under
**Analog Sticks**, each stick has a **Deadzone** (16%, sm64coopdx's; round, so a push keeps its direction), a **Range** (how far is all
the way, for a stick that never reaches its edge), a **Curve**, a **Minimum** (an anti-deadzone) and a
**Sensitivity**, and can be turned a quarter (for a controller held sideways) or have its axes inverted; the right
stick's response is the free camera's. **Disable Gamepads** has the game read the keyboard alone. A controller the game
doesn't know can be given a mapping in SDL's format: put a `gamecontrollerdb.txt` (from SDL_GameControllerDB, or a
mapping tool) beside your settings. Under **Camera**, **Free Camera** (off by default) lets the right
stick turn the view around Mario, except in cutscenes, dialogs, C-up and rooms with a fixed camera; it has turning and
tilting speeds, and either can be inverted, and **Mouse Look** lets the mouse turn it too, holding the cursor while it
does. It keeps out of walls, the ground and ceilings (unless **Collision** is off); where there is no room for it the
game's own camera takes over until there is. With **L Centering**, holding L turns it behind Mario; with **D-Pad
Turning**, Left and Right turn it an eighth of the way round, Up straightens it to the nearest eighth, and Down locks
its turning. While it turns the view the right stick presses no C buttons.

**Where settings and saves are kept.** The release is portable: it comes with a `portable.txt`, so your settings,
your saves and the ROMs you loaded are kept in the program's own folder. Without that file they go to
`%LOCALAPPDATA%\B3313Recompiled`. Each version has a save of its own in the `saves` folder: `b3313.a2ae.mp.bin`,
`b3313.v102h3.mp.bin` and `b3313.v102h3ua.mp.bin`.

**Vulkan and Direct3D 12.** The program draws through Vulkan. It can use Direct3D 12 instead, but that needs
Microsoft's `dxil.dll`, which this project isn't allowed to give out. If you want Direct3D 12, download a
[DirectX Shader Compiler release](https://github.com/microsoft/DirectXShaderCompiler/releases) and put its
`bin\x64\dxil.dll` next to the program; it then uses Direct3D 12 by itself. The menu has no choice between the two,
but `graphics.json` in the program's folder has one: its `"api_option"` is `"Auto"`, which picks Direct3D 12 when
`dxil.dll` is there; set it to `"Vulkan"` to keep Vulkan with the file there.

## Updating

A newer Extended Multiplayer panel downloads a newer release of this program when you press **Download**, and copies
your saves and settings over from the old one. If you update by hand, copy the `saves` folder and the `.json` files
from the old program's folder into the new one.

## Troubleshooting

- **"This ROM and this program do not match."** You loaded a B3313 ROM that isn't one of the multiplayer ROMs it
  plays: a plain B3313 ROM, or a multiplayer ROM that another version of Extended Multiplayer's panel built. If the
  panel built it, update B3313 Recompiled or Extended Multiplayer so that the two match.
- **A message about a `.toml` file.** The program reads its `.toml` files, two for each version, from its own folder,
  or from the folder it is started in if that holds an `assets` folder. Don't mix files from different releases.
- **The panel says "Not with the recomp".** That server keeps its own save for its players, which the recompiled game
  can't play yet. Join that server with the emulator.
- **The program shows nothing or closes at once.** It needs Vulkan, so make sure your graphics driver is up to date.

## Limits and what has been tested

- **Windows only, 64-bit.** The project this one is based on also builds for Linux; this fork hasn't been built or
  tested there.
- **Bots:** a bot can't take a picture of this program's screen, and the panel's bot games always use the emulator.
- **Tested on one PC** (Windows 11):
  - In each of the three versions, the game went from the title screen through the file select into the castle
    grounds, and played a scripted two minutes of running, jumping, punching and swimming without a crash, at a steady
    30 frames a second.
  - With Extended Multiplayer, in A2AE, it joined a server with three simulated players and showed the chat, the minimap
    with their dots and its own player's outfit, and a bot's warp took it into a level.
  - Release 0.2.0's zip, unpacked on its own, joined a server in each of the three versions beside three simulated
    players, where a bot warped it into a level, took it to another player and had it follow them.
  - In the same zip a bot's warp took the game through every area of every level it could reach, a few seconds in
    each: 313 areas in A2AE, 349 in 1.0.2 hotfix 3 and 350 in 1.0.2 with the Unabandoned tweaks, and it closed in
    none. Left out were the areas Extended Multiplayer refuses to warp into because they stop B3313 itself (area 7 of
    level 8 in every version, and three more in the 1.0.2 versions), and three areas of A2AE the warp did not reach
    (8-4, 16-6 and level 34's first).
  - A person played a version of the program with the game's code converted ahead of time: sound, doors, a painting
    and a warp, and a star collected and saved that was still counted after a restart.
  - The 0.1.0 release zip (A2AE alone), unpacked on its own, played the same scripted route.
  - A person played release 0.6.0's program in A2AE with an 8BitDo Ultimate 3C+ controller (on its 2.4 GHz dongle, as
    an Xbox controller): the menu by controller and mouse, its button pictures and lists of binds switching between
    them, rumble, and the button that closes the menu staying out of the game. From a button read to the picture on
    screen took about 2 ms at Framerate Original.
- **B3313's own traps stop it, as they stop an emulator:** the 1-up that crashes the game on purpose (the chasing
  Luigi of Inside the Walls is one), and anything else that makes the game use a pointer to nothing. An emulator
  freezes there; this program closes.
- **Not tested yet:** a person playing the 1.0.2 versions, a session together with emulator players (whether objects
  and the world stay in sync between the two), typing in the chat from this program's window, other PCs and graphics
  cards, PlayStation, Nintendo and other controllers, a controller plugged in while the game runs, and long play
  sessions.

## How it works, in more detail

The program is a fork of [Super Mario 64: Recompiled](https://github.com/n64hub/super-mario-64-recomp), a native port
of vanilla Super Mario 64, pointed at B3313's multiplayer ROMs. Upstream's README is kept as
[`docs/UPSTREAM-README.md`](docs/UPSTREAM-README.md).

Upstream converts the game's code to C ahead of time and builds it into the program. This fork can't do that for a
release, since the result would be the game's code, so it converts the code when the game starts instead, with
[N64Recomp](https://github.com/N64Recomp/N64Recomp)'s live recompiler. It runs the result on
[N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) and draws it with [RT64](https://github.com/rt64/rt64).
The game's sound program, which ran on the N64's audio chip, is run by an interpreter from the copy the game loads out
of your ROM.

Two files for each version tell the recompiler where the game's functions are and how to convert them: for A2AE,
`a2ae-mp.toml` and `syms/a2ae-mp.syms.toml`, and likewise `v102h3-mp.toml` and `v102h3ua-mp.toml` with theirs. They
hold addresses, names and settings, but no code. Each names the ROM it was made for, and so does the program, which
refuses files made for any other. The three versions keep their code in the same places, so most of what was learned
about A2AE's code applies to the other two as well.

[BUILDING.md](BUILDING.md) says how to build the program and make those files yourself.

## Credits

Built on these projects, kept as submodules in `lib/`:

- [N64Recomp](https://github.com/N64Recomp/N64Recomp), the recompiler, including its live recompiler;
- [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime), the runtime;
- [RT64](https://github.com/rt64/rt64), the renderer;
- [RecompFrontend](https://github.com/N64Recomp/RecompFrontend), the launcher, menus and input;
- [N64Recomp-browser](https://github.com/n64hub/N64Recomp-browser), whose patches upstream applies;
- [n64decomp/sm64](https://github.com/n64decomp/sm64), the Super Mario 64 decompilation, whose names for vanilla's
  functions help find B3313's;
- xBRZ 1.9 by Zenju (`lib/xbrz`), which upscales the text for Hi-res Font.

The menus use the Lato typeface, with Noto Emoji and PromptFont, all under the SIL Open Font License
(`assets/FONTS-LICENSE.txt`). Lato replaces upstream's Chiaro, whose license doesn't allow giving it out.

B3313 is a ROM hack by its own team. This project isn't affiliated with or endorsed by Nintendo, the B3313 team, or
the authors of any of the projects above.

## License

GPL-3.0 ([`COPYING`](COPYING)), like upstream. Each submodule keeps its own license: the decompilation in `lib/sm64` is
CC0, and `lib/xbrz` is GPL-3.0 (`lib/xbrz/License.txt`) with its author's exception, at the top of each of its files.
