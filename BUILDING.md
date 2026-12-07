# Building B3313 Recompiled

This page is for building the program yourself. To play, you don't need any of it: see the [README](README.md).

## What you need

On 64-bit Windows:

- **Visual Studio 2022** or its Build Tools, with "Desktop development with C++" (the C++ x64 tools and a Windows SDK);
- **LLVM**, for its `clang-cl` compiler, installed in `%ProgramFiles%\LLVM` (or set `LLVM_BIN` to its `bin` folder);
- **CMake** and **Ninja** on `PATH` (Visual Studio's "C++ CMake tools for Windows" component brings both);
- **Git for Windows**, whose bash runs the build script, installed in `%ProgramFiles%\Git` (or set `GIT_BASH` to its
  `bash.exe`).

The release was built with Visual Studio 2022 Build Tools (MSVC 14.44), clang-cl 23.1.3, CMake 4.4.4 and Ninja 1.13.2.
Other versions haven't been tried.

## Building

Clone the repository with its submodules into a short folder, since some of their paths are long, and build:

```
git -c core.longpaths=true clone --recursive https://github.com/Anon3213/B3313-Recompiled C:\src\b3313-recomp
cd C:\src\b3313-recomp
tools\devenv.bat "tools/build_a2ae.sh live-release"
```

`tools\devenv.bat` finds Visual Studio's tools and clang-cl and runs the command in Git's bash. The program ends up in
`build-live-release\B3313LiveRecompiled.exe`, with `SDL2.dll`, `dxcompiler.dll` and `dxil.dll` beside it. CMake's
output goes to `build-live-release\configure.log`.

The program reads its `assets` folder and its `.toml` files from the folder it is started in, or, if that has no
`assets`, from its own folder or the one above it, which for a build is the repository's. For example, from the
repository's folder:

```
build-live-release\B3313LiveRecompiled.exe --rom "<path to the multiplayer ROM>"
```

A few things to know:

- **SDL2 is downloaded** the first time CMake configures. To use a copy already on your disk, pass its folder after the
  build's name: `tools/build_a2ae.sh live-release -DFETCHCONTENT_SOURCE_DIR_SDL2=<folder>`. Any option there goes to
  CMake.
- **The C and C++ runtimes are linked into the program.** Only the prebuilt `dxcompiler.dll` and `dxil.dll` need the
  Visual C++ runtime's DLLs, which the release carries beside them.
- **The first configure patches the submodules**, so `git status` shows them as modified afterwards. That is expected.
  Three sets of patches are applied in order, each only if it isn't in already:
  1. N64Recomp-browser's own (`lib/N64Recomp-browser/patches`), as upstream does;
  2. [`runtime-patches/`](runtime-patches/README.md), as upstream does;
  3. [`lib-patches/`](lib-patches/README.md), this fork's own changes to N64ModernRuntime, N64Recomp, RecompFrontend
     and RT64. Its README says what each one does and how to apply them by hand.

### Other builds

`tools/build_a2ae.sh` builds these, each in its own folder:

| Build | Folder | What it is |
|---|---|---|
| `live-release` | `build-live-release` | The program players get: optimized, no console window. |
| `live` | `build-live` | The same with a console that shows its log, and debugging information. |
| `rspcheck` | `build-rspcheck` | A test program that runs the game's sound program two ways and compares them. Run it with `A2AE_RSP_CHECK=1`. |
| `mp` | `build-mp` | A2AE's code converted ahead of time and built in. |
| *(none)* | `build` | Plain A2AE, without multiplayer, converted ahead of time. |

`rspcheck`, `mp` and the plain build need code converted ahead of time: the game's by `tools/recomp_a2ae.sh` (`mp`
for the `mp` build, no argument for the plain one), and the sound program's by RSPRecomp, which `tools/recompile.sh`
runs. `tools/build_n64recomp.sh` builds N64Recomp and RSPRecomp. These builds are for development only. Never publish
them, or the converted code: it is the game's code.

## Making the configuration files

Two files for each version of B3313, `<version>-mp.toml` and `syms/<version>-mp.syms.toml`, tell the recompiler where
the game's functions are and how to convert them. The versions are `a2ae`, `v102h3` (1.0.2 hotfix 3) and `v102h3ua`
(1.0.2 hotfix 3 with Unabandoned tweaks), as Extended Multiplayer names them. The files are in the repository, so you
only need to make them again when a multiplayer ROM changes, as it may in a new version of Extended Multiplayer. A
program plays only the ROMs its files were made for.

To make a version's files, run `tools/recomp_a2ae.sh live <version>` with:

- `B3313_MULTIPLAYER` set to a checkout of B3313 Extended Multiplayer in which that version's multiplayer ROM has been
  built (`Bee/<version>-multiplayer.z64` and its `.sym`, and `TrollEngine/Multiplayer`'s objects; that project's
  `BUILDING.md` says how);
- vanilla Super Mario 64 (USA) at `roms/sm64.us.z64`;
- [uv](https://docs.astral.sh/uv/), which runs `tools/find_funcs.py`;
- Python 3.11 or newer on `PATH` as `python`, which runs `tools/ra_returns.py` and `tools/caller_returns.py`.

The script copies the multiplayer ROM into `roms/` (which git ignores) and finds its functions, starting from the ones
the Super Mario 64 decompilation names (`tools/find_funcs.py`, with `syms/sm64.us.syms.toml`) and from what
`tools/versions/<version>.txt` says of the version: a few functions the search can't reach, and the names of the two
Troll Engine functions the configuration hooks, which lie at different addresses in each version. Then it writes both
files, with the ROM's hashes in a `[rom]` table. The build reads the ROMs the program plays from those tables, so a
program and its files always belong together.

Two more scripts then write instruction patches into the configuration, between marker lines, for hand-written code a
recompiler would get wrong: `tools/ra_returns.py` for functions that return through a copy of `$ra`, and
`tools/caller_returns.py` for a function that leaves by a branch into the function that called it. Their first lines
say why. The whole run takes a few minutes for each version.

Every version's `<version>-mp.toml` is written from `a2ae.toml`: edit that, never a `-mp` one. The three versions keep
their code segments at the same places, and the game functions the configuration hooks are the same in each, so one
file serves them all; only the multiplayer code's place in the ROM differs, which the script reads from the `.sym`.

## Checking the code

This fork's own code is held to strict linters and formatters. Upstream's files keep upstream's style, including the
lines this fork changed in them.

- **C++** (`src/game/hooks.cpp`, `src/main/games.*`, `src/main/live_recomp.*`, `src/main/rsp_*`): LLVM's clang-format
  and clang-tidy, with the settings in `tools/own.clang-format` and `tools/own.clang-tidy`. The first lines of each
  give the commands. clang-tidy reads a build's `compile_commands.json`.
- **Python** (the tools in `tools/`): `uvx ruff check` and `uvx ruff format --check` (`ruff.toml`), and pyright in
  strict mode (`pyrightconfig.json`):
  `uv run --no-project --with rabbitizer --with xxhash --with pyright pyright`.
- **Shell scripts**: `uvx --from shellcheck-py shellcheck -o all -e SC2250 tools/build_a2ae.sh tools/recomp_a2ae.sh`,
  and `uvx --from shfmt-py shfmt -i 4 -ci -sr -w` on the same two files to format them.

## Packing a release

`tools/pack_live.py` packs the built program and its complete source into two zips under `dist\`, with
`SHA256SUMS.txt` beside them. It refuses to run while the repository has uncommitted changes, or while
`build-live-release` is not built from that commit (Ninja's dry run must find nothing to do), so that everything comes
from one commit. The zips are named by `version_string` in `src/main/main.cpp`. The source zip also holds the source
releases of SDL2 and FreeType, which it downloads into `dist\sources\` the first time and checks by SHA-256, and a
`BUILDING.txt` for building from that zip.

A new release needs a new pin in Extended Multiplayer, whose panel downloads this program by its exact size and
SHA-256 (`bridge/src/recomp_download.rs`).

## What else is here

`tools/` also holds upstream's scripts (`release.sh`, `build_web.sh` and others). They are for vanilla
Super Mario 64 and aren't kept up for this fork, and neither is upstream's web build. Upstream's GitHub workflow is left
out, since nothing here builds vanilla's program any more. [`docs/architecture.md`](docs/architecture.md) is
upstream's notes on how the game and its recompilation fit together.
