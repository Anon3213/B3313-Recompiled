# B3313 Recompiled

B3313 Recompiled lets you play [B3313 Extended Multiplayer](https://github.com/Anon3213/B3313-Extended-Multiplayer)
as a native Windows program instead of in an emulator. It plays the A2AE version of B3313, and you can join the same
sessions as players who use the emulator.

It is optional. The emulator remains the main way to play Extended Multiplayer; this is an alternative for anyone who
wants it.

> **Made with AI.** This fork's code, scripts and documents were written by AI agents (Claude), directed and
> play-tested by a person, as was the upstream project it starts from. None of it is offered to the projects it builds
> on, several of which don't accept AI-written code.

## How it works, in short

The program contains none of the game. Each time you start the game, it reads the game's code out of your own
multiplayer ROM and turns it into native code for your PC, which takes about half a second. Then it runs that code
and draws the game with a modern renderer.

Because the program is made for one ROM, it plays exactly one: the A2AE multiplayer ROM that Extended Multiplayer's
panel builds. It refuses any other.

## What you need

- **64-bit Windows** with a graphics driver that supports Vulkan (every current driver does).
- **B3313 Extended Multiplayer's panel**, set up with your own **Super Mario 64 (USA)** ROM and the **B3313 patch**
  for *Unabandoned A2 Anniversary Edition*. The panel builds the multiplayer ROM from those two.

The multiplayer ROM this release plays has the SHA-256
`96c769ba188d7d59e2396494140b25202bab90d58d4b7a7e6269da1bc8d2380d`. It is the one Extended Multiplayer 0.5.2 builds,
and later versions build the same ROM until their game patch changes.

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

1. Download `B3313Recompiled-0.1.0-windows-x64.zip` from the [releases page](https://github.com/Anon3213/B3313-Recompiled/releases)
   and unzip it.
2. Run `B3313LiveRecompiled.exe` from its folder.
3. Press **Load ROM** and pick your multiplayer ROM. The panel keeps it at
   `%APPDATA%\B3313 Extended Multiplayer\game\B3313 Extended Multiplayer.z64`.
4. Press **Start Game**. The program remembers the ROM, so next time you only need **Start Game**.

You can skip the launcher with `B3313LiveRecompiled.exe --rom "<path to the multiplayer ROM>"`, which checks the ROM
and starts the game at once. `--window 1280x960` sets the size of the window it opens.

## Controls

A controller and the keyboard both work. These are the defaults; change them in the **Controls** menu, and your
changes are kept.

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
| Open the menu | Back (View) | Esc |

On a controller, Xbox A, X, the right trigger and the stick clicks are left free in the game.

## Settings

Press Esc, or Back on a controller, to open the menu. Most settings are on the **Graphics** tab:

- **Framerate** starts at **Original**: the game's own 30 frames a second. **Display** and **Manual** draw extra frames
  in between for smoother motion. Only the text boxes, menus and screen transitions are marked up for that, so some
  things, such as parts of Mario, the sky and snow, may jump between frames.
- **Aspect Ratio** starts at **Expand**, which fills a widescreen window with the 3D world. The game's 2D drawing,
  such as the HUD, stays 4:3 in the middle. **Original** keeps the whole picture 4:3.
- **Hi-res Font** (off by default) smooths the HUD, the power meter and the letters of dialogs and menus, upscaled from
  the game's own pixel art the first time each is drawn.
- **Copy Frames to RAM** (off by default) copies every frame back into the console's memory, as the N64 does. The game
  doesn't need it; it is there in case something does.
- **Resolution**, **MS Anti-Aliasing** and **Window Mode** work as you'd expect. F11 or Alt+Enter switches between a
  window and full screen.

**Where settings and saves are kept.** The release is portable: it comes with a `portable.txt`, so your settings,
your save (`saves\b3313.a2ae.mp.bin`) and the ROM you loaded are kept in the program's own folder. Without that file
they go to `%LOCALAPPDATA%\B3313Recompiled`.

**Vulkan and Direct3D 12.** The program draws through Vulkan. It can use Direct3D 12 instead, but that needs
Microsoft's `dxil.dll`, which this project isn't allowed to give out. If you want Direct3D 12, download a
[DirectX Shader Compiler release](https://github.com/microsoft/DirectXShaderCompiler/releases) and put its
`bin\x64\dxil.dll` next to the program; it then uses Direct3D 12 by itself. There is no setting to choose between the
two.

## Updating

A newer Extended Multiplayer panel downloads a newer release of this program when you press **Download**, and copies
your saves and settings over from the old one. If you update by hand, copy the `saves` folder and the `.json` files
from the old program's folder into the new one.

## Troubleshooting

- **"This ROM is the correct game, but the wrong version."** You loaded a B3313 ROM that isn't the multiplayer ROM:
  the plain B3313 ROM, another version of B3313, or a multiplayer ROM from a different Extended Multiplayer patch.
  (The message's mention of "NTSC-U" comes from the project this one is based on and doesn't apply here.) Load the ROM
  the panel builds.
- **A message about `a2ae-mp.toml`.** The program reads its two `.toml` files from the folder it is started in. Start
  it from its own folder, and don't mix files from different releases.
- **The panel says "Not with the recomp".** That server keeps its own save for its players, which the recompiled game
  can't play yet. Join that server with the emulator.
- **The program shows nothing or closes at once.** It needs Vulkan, so make sure your graphics driver is up to date.

## Limits and what has been tested

- **Only A2AE.** The other versions Extended Multiplayer plays (1.0.2 hotfix 3, with and without the Unabandoned
  team's changes) aren't supported.
- **Windows only, 64-bit.** The project this one is based on also builds for Linux; this fork hasn't been built or
  tested there.
- **Bots:** a bot can't take a picture of this program's screen, and the panel's bot games always use the emulator.
- **Tested on one PC** (Windows 11):
  - The game went from the title screen through the file select into the castle grounds, and played a scripted two
    minutes of running, jumping, punching and swimming without a crash, at a steady 30 frames a second.
  - With Extended Multiplayer, it joined a server with three simulated players and showed the chat, the minimap with
    their dots and its own player's outfit, and a bot's warp took it into a level.
  - A person played a version of the program with the game's code converted ahead of time: sound, doors, a painting
    and a warp, and a star collected and saved that was still counted after a restart.
  - The release zip, unpacked on its own, played the same scripted route.
- **Not tested yet:** a session together with emulator players (whether objects and the world stay in sync between
  the two), typing in the chat from this program's window, other PCs and graphics cards, and long play sessions.

## How it works, in more detail

The program is a fork of [Super Mario 64: Recompiled](https://github.com/n64hub/super-mario-64-recomp), a native port
of vanilla Super Mario 64, pointed at B3313 A2AE's multiplayer ROM. Upstream's README is kept as
[`docs/UPSTREAM-README.md`](docs/UPSTREAM-README.md).

Upstream converts the game's code to C ahead of time and builds it into the program. This fork can't do that for a
release, since the result would be the game's code, so it converts the code when the game starts instead, with
[N64Recomp](https://github.com/N64Recomp/N64Recomp)'s live recompiler. It runs the result on
[N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) and draws it with [RT64](https://github.com/rt64/rt64).
The game's sound program, which ran on the N64's audio chip, is run by an interpreter from the copy the game loads out
of your ROM.

The two files `a2ae-mp.toml` and `syms/a2ae-mp.syms.toml` tell the recompiler where the game's functions are and how to
convert them. They hold addresses, names and settings, but no code. Both name the ROM they were made for, and so does
the program, which refuses files made for any other.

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
CC0, and `lib/xbrz` is GPL-3.0 with its author's exception (`lib/xbrz/License.txt`).
