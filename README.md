# B3313 Recompiled

> **Made with AI.** This fork's changes, its code, scripts and documents, were written by AI agents (Claude),
> directed and play-tested by a person, as was the upstream project it starts from. None of it is offered to the
> projects it builds on, several of which don't take AI-written code.

An optional way to play the A2AE version of [B3313 Extended Multiplayer](https://github.com/Anon3213/B3313-Extended-Multiplayer)
as a native Windows program instead of in an emulator. The emulator stays the main way to play; this is an
alternative for whoever wants it.

The program holds none of the game. When it starts it reads the game's machine code out of your own multiplayer ROM
and recompiles it to native code in memory, with [N64Recomp](https://github.com/N64Recomp/N64Recomp)'s live
recompiler, then runs it on [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) with
[RT64](https://github.com/rt64/rt64) drawing it. This takes about half a second. The game's audio microcode is
likewise run from the copy the game loads from your ROM.

It is a fork of [n64hub/super-mario-64-recomp](https://github.com/n64hub/super-mario-64-recomp), a recompilation of
vanilla Super Mario 64, pointed at B3313 A2AE. Upstream's README is kept as
[`docs/UPSTREAM-README.md`](docs/UPSTREAM-README.md).

## What it needs from you

This repository holds no Nintendo code or assets, no ROM and nothing extracted from one. To play you need:

- your own **Super Mario 64 (USA)** ROM;
- the **B3313 patch** for *Unabandoned A2 Anniversary Edition* (from romhacking.com);
- **B3313 Extended Multiplayer**'s panel, which builds the multiplayer ROM from those two.

The program plays exactly one ROM: the A2AE multiplayer ROM that Extended Multiplayer 0.5.2's panel builds, SHA-256
`96c769ba188d7d59e2396494140b25202bab90d58d4b7a7e6269da1bc8d2380d`. It refuses any other ROM, and it refuses its
configuration files (`a2ae-mp.toml` and `syms/a2ae-mp.syms.toml`) if they were made for another ROM. When the
multiplayer ROM changes in a later version of Extended Multiplayer, those two files must be made again
(["Making the configuration files"](#making-the-configuration-files)).

## Playing

From Extended Multiplayer's panel: on the **Play** page, choose the program under **Recompiled game**, and Join starts
it with your multiplayer ROM. The command line's equivalent is `b3313-bridge play --recomp <program>`. Both are in
Extended Multiplayer's releases after 0.5.2, not in 0.5.2 itself.

On its own, from the folder that holds its `assets` folder and its two `.toml` files:

```
B3313LiveRecompiled.exe --rom "<the multiplayer ROM>"
```

The panel keeps the ROM it builds in `%APPDATA%\B3313 Extended Multiplayer\game\B3313 Extended Multiplayer.z64`.
Started without `--rom`, the program opens its launcher, where **Load ROM** picks the ROM and **Start Game** starts it.

Settings and saves are kept beside the program when a `portable.txt` is there, and otherwise in
`%LOCALAPPDATA%\B3313Recompiled`.

## Status and limits

- **Only A2AE.** The other versions Extended Multiplayer plays (1.0.2 hotfix 3, with and without the Unabandoned
  team's changes) are not supported.
- **Windows only, x64.** Upstream builds for Linux too; this fork has not been built or tested there.
- **Tested on one PC** (Windows 11):
  - The load-time program went from the title screen through the file select into the castle grounds, and played a
    scripted 114 seconds of running, jumping, punching and swimming with no crash, at the game's 30 frames a second.
  - With Extended Multiplayer's bridge it joined a server on the same PC with three simulated players, drew the chat,
    the minimap with their dots and its own player's outfit, and a bot's warp took it into a level. The other players'
    characters with their name tags were seen drawn by the multiplayer program recompiled ahead of time, which runs
    the same multiplayer code.
  - A person played the plain A2AE program (the same runtime, with the code recompiled ahead of time, in a build of
    before this fork dropped upstream's patches): sound, doors, a painting and a hole warp, and a star collected and
    saved that was still counted after a restart.
  - A fresh `git clone --recursive` of this repository built as described below and reached the title screen.
- **Not tested:** a session with players who use the emulator (object and world sync between the two), typing the chat
  in this program's window, other PCs and graphics cards, and long play.
- **Motion:** the game runs at its own 30 frames a second, and the frame rate setting (Graphics) starts at Original,
  which draws only those. Display or Manual has RT64 draw frames in between, but only the text boxes, menus and screen
  transitions are tagged for that; elsewhere RT64 guesses which parts belong together, and some, such as Mario's
  parts, the sky and snow, may jump between frames.
- **Graphics:** the release draws through Vulkan, which needs a Vulkan driver (every current graphics driver for
  Windows has one). Direct3D 12 needs Microsoft's `dxil.dll`, which this project may not give out: put the `dxil.dll`
  of a [DirectX Shader Compiler release](https://github.com/microsoft/DirectXShaderCompiler/releases) (its
  `bin\x64\dxil.dll`) beside the program, and the Graphics API setting offers D3D12, which Auto then picks. Without it
  the program uses Vulkan alone (`lib-patches/rt64.patch`).
- A bot cannot take a picture of this program (RT64 leaves no frame in the console's memory), and it cannot join a
  server that keeps the save its players play (Extended Multiplayer's `progress = own`).

## Building

You need, on 64-bit Windows (it was built on Windows 11):

- **Visual Studio 2022** or its Build Tools, with the C++ x64 tools and a Windows SDK ("Desktop development with C++");
- **LLVM** (clang-cl), in `%ProgramFiles%\LLVM` or named by `LLVM_BIN`;
- **CMake** and **Ninja** on `PATH` (Visual Studio's "C++ CMake tools for Windows" component brings both);
- **Git for Windows**, whose bash runs the build script (in `%ProgramFiles%\Git` or named by `GIT_BASH`).

It was built with Visual Studio 2022 Build Tools (MSVC 14.44), clang-cl 23.1.3, CMake 4.4.4 and Ninja 1.13.2; other
versions were not tried.

Clone it with its submodules, into a short folder, as some of their paths are long:

```
git -c core.longpaths=true clone --recursive <this repository's URL> C:\src\b3313-recomp
cd C:\src\b3313-recomp
tools\devenv.bat "tools/build_a2ae.sh live-release"
```

`tools\devenv.bat` sets up Visual Studio's tools and clang-cl and runs the command in Git's bash. The program is
`build-live-release\B3313LiveRecompiled.exe`, with `SDL2.dll`, `dxcompiler.dll` and `dxil.dll` beside it. Run it from
the repository's folder, where `assets` and the two `.toml` files are. CMake's output is in
`build-live-release\configure.log`. The C and C++ runtimes are linked into the program (`CMakeLists.txt`); only the
prebuilt `dxcompiler.dll` and `dxil.dll` load the Visual C++ runtime's DLLs, which the release pack carries beside them.

The first configure downloads SDL2's development release from its GitHub releases. To use one already on the disk,
name it after the build: `tools/build_a2ae.sh live-release -DFETCHCONTENT_SOURCE_DIR_SDL2=<folder>`; any option there
goes to CMake.

The first configure also patches the submodules, so `git status` shows them modified afterwards; that is expected.
Three sets of patches are applied, each only if it is not in already:

1. N64Recomp-browser's own (`lib/N64Recomp-browser/patches`), as upstream does;
2. `runtime-patches/`, as upstream does;
3. `lib-patches/`, this fork's own changes to N64ModernRuntime, N64Recomp, RecompFrontend and RT64.
   [`lib-patches/README.md`](lib-patches/README.md) says what each does and how to apply them by hand.

`tools/build_a2ae.sh live` makes a development build with a console in `build-live\`. The other builds it names
(`mp`, the plain build, `rspcheck`) need code recompiled ahead of time from a ROM by `tools/recomp_a2ae.sh` and are
for development only: never publish recompiled code.

`tools/pack_live.py` packs a built program and its complete source into two zips under `dist\`, refusing to run with
uncommitted changes. The source zip holds the source releases of SDL2 and FreeType too, which it fetches into
`dist\sources\` the first time and checks by SHA-256.

### Making the configuration files

`a2ae-mp.toml` and `syms/a2ae-mp.syms.toml` list where the game's functions are and how to recompile them. They hold
addresses, names and settings, no code. `tools/recomp_a2ae.sh live` makes them from the multiplayer ROM, which is only
needed when that ROM changes. It needs:

- `B3313_MULTIPLAYER` naming a checkout of B3313 Extended Multiplayer in which the A2AE multiplayer ROM has been built
  (`Bee/a2ae-multiplayer.z64` and `.sym`, and `TrollEngine/Multiplayer`'s objects; that project's `BUILDING.md` says
  how);
- vanilla Super Mario 64 (USA) at `roms/sm64.us.z64`;
- [uv](https://docs.astral.sh/uv/), which runs the Python scripts.

The script copies the multiplayer ROM to `roms/` (git ignores it), finds its functions starting from vanilla's
(`tools/find_funcs.py`, using the decomp's symbols in `syms/sm64.us.syms.toml`) and writes both files, with the ROM's
hashes in a `[rom]` table. The build takes the program's ROM from that table, so a program and its files always
belong together. Edit `a2ae.toml`, never `a2ae-mp.toml`, which is written from it.

### Checking the code

This fork's own code is held to linters and formatters; upstream's files are left in upstream's style, this fork's
lines in them included. The C++ (`src/game/hooks.cpp`, `src/main/live_recomp.*`, `src/main/rsp_*`) is checked by
LLVM's clang-format and clang-tidy with `tools/own.clang-format` and `tools/own.clang-tidy`, whose first lines give
the commands; clang-tidy reads a build's `compile_commands.json`. The Python tools are checked by
`uvx ruff check`, `uvx ruff format --check` (`ruff.toml`) and pyright in strict mode (`pyrightconfig.json`):
`uv run --no-project --with rabbitizer --with xxhash --with pyright pyright`. The shell scripts are checked by
`uvx --from shellcheck-py shellcheck -o all -e SC2250 tools/build_a2ae.sh tools/recomp_a2ae.sh` and formatted by
`uvx --from shfmt-py shfmt -i 4 -ci -sr -w` on the same two files.

### What else is here

`tools/` also holds upstream's scripts (`recompile.sh`, `release.sh`, `build_web.sh` and others), which are for
vanilla Super Mario 64 and are not kept up for this fork. The same goes for upstream's web build. Upstream's GitHub
workflow, which builds vanilla's program, is left out, as nothing here builds that program any more.

## Fonts

The menus use Lato (`assets/LatoLatin-Regular.ttf`, `LatoLatin-Bold.ttf`), with Noto Emoji and PromptFont, all
under the SIL Open Font License (`assets/FONTS-LICENSE.txt` for the first two, RmlUi's copy of their license). Lato
replaced upstream's Chiaro, which is Fontworks' typeface, all rights reserved, and so is not in this fork. `FONTS` in
`tools/pack_live.py` and the names `src/main/main.cpp` registers swap a font.

## Credits

Built on, through the submodules in `lib/`:

- [N64Recomp](https://github.com/N64Recomp/N64Recomp), the recompiler and its live recompiler (inside
  N64ModernRuntime);
- [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime), the runtime;
- [RT64](https://github.com/rt64/rt64), the renderer;
- [RecompFrontend](https://github.com/N64Recomp/RecompFrontend), the launcher, menus and input;
- [N64Recomp-browser](https://github.com/n64hub/N64Recomp-browser), whose patches upstream applies;
- [n64decomp/sm64](https://github.com/n64decomp/sm64), the Super Mario 64 decompilation, whose symbols name
  vanilla's functions;
- xBRZ 1.9 by Zenju (`lib/xbrz`), which upscales the game's text for the Hi-res
  Font option.

B3313 is a ROM hack by its own team. This project is not affiliated with or endorsed by Nintendo, the B3313 team, or
the authors of any of the projects above.

## License

GPL-3.0 ([`COPYING`](COPYING)), as upstream. Each submodule keeps its own license; the decomp in `lib/sm64` is CC0,
and `lib/xbrz` is GPL-3.0 with its author's exception (`lib/xbrz/License.txt`).
