"""Packs the load-time build for giving out: the program and what it needs to run, the complete source it is built
from (it is GPL-3), and SHA-256 sums of both.

The program is build-live-release/B3313LiveRecompiled.exe, which `tools/build_a2ae.sh live-release` builds
(Release: a windowed program with no console). Every file is picked by name: the build folder also holds files of no
use to a player (file_to_c.exe, stale libraries). This repository must have no uncommitted changes, so that the program,
its files and the source all come from its commit.

Writes, into the output folder (dist/ in this repository unless named):
  <name>.zip         the program, its DLLs, assets, controller mappings, portable.txt, the two .toml files it
                     recompiles the game by, COPYING, THIRD-PARTY-NOTICES.txt and SHA256SUMS.txt of those
  <name>-source.zip  this repository at its commit (its build scripts in tools/ included), less the files taken from
                     the decomp it does not need (SOURCE_LEFT_OUT), RecompiledFuncsMP/rom_hash.h, the lib trees as the
                     program was built from them (patched) less binaries the build does not use (LIB_LEFT_OUT), and
                     BUILDING.txt
  SHA256SUMS.txt     of the two zips
It refuses to finish if a file it packed names the home folder, and lists what the source lacks: the sources of the
prebuilt libraries the program carries (MISSING_SOURCES).

Usage: pack_live.py [<output folder>]
"""

import hashlib
import io
import re
import subprocess
import sys
import tarfile
import zipfile
from dataclasses import dataclass
from pathlib import Path

# This repository: the folder above this script's.
REPO = Path(__file__).resolve().parent.parent
BUILD = REPO / "build-live-release"
LIB = REPO / "lib"

# The fonts the menus use, under assets/: change this list (and the names main.cpp registers and assets/recomp.rcss
# asks for) to swap one. Chiaro is Fontworks', all rights reserved: it may not be given out (README.md, "Fonts"), so
# this script warns while it is listed.
FONTS = ["ChiaroNormal.otf", "ChiaroBold.otf", "NotoEmoji-Regular.ttf", "promptfont/promptfont.ttf"]
NOT_REDISTRIBUTABLE = {"ChiaroNormal.otf", "ChiaroBold.otf"}

PROGRAM = "B3313LiveRecompiled.exe"
BUILT_FILES = [PROGRAM, "SDL2.dll", "dxcompiler.dll", "dxil.dll"]
REPO_FILES = ["recompcontrollerdb.txt", "a2ae-mp.toml", "syms/a2ae-mp.syms.toml", "COPYING"]

# The repository's files the source leaves out: the decomp's symbols and what reads them (vanilla Super Mario 64's
# configuration and audio microcode's), and plain A2AE's syms file, named by them; none builds the load-time program.
SOURCE_LEFT_OUT = [
    "syms/sm64.us.syms.toml",
    "syms/sm64.us.datasyms.toml",
    "syms/a2ae.datasyms.toml",
    "syms/a2ae.syms.toml",
    "aspMain.us.toml",
    "us.toml",
]
# The lib trees' projects, the submodules under lib/ (lib/xbrz is this repository's own).
LIB_PROJECTS = ["rt64", "N64ModernRuntime", "RecompFrontend", "N64Recomp-browser"]
# Binaries in the lib trees that the build does not use: other platforms', other dependencies', tools' and demos'.
LIB_LEFT_OUT = [
    "rt64/src/contrib/dxc/bin/arm64",
    "rt64/src/contrib/dxc/lib/arm64",
    "rt64/src/contrib/mupen64plus-win32-deps/boost-1.81.0",
    "rt64/src/contrib/mupen64plus-win32-deps/nasm-2.16.01",
    "rt64/src/contrib/mupen64plus-win32-deps/gawk-3.1.6-1",
    "rt64/src/contrib/mupen64plus-win32-deps/freetype-2.13.0",
    "rt64/src/contrib/mupen64plus-win32-deps/libpng-1.6.39",
    "rt64/src/contrib/mupen64plus-win32-deps/zlib-1.2.13",
    "rt64/src/contrib/mupen64plus-win32-deps/SDL2_net-2.2.0",
    "rt64/src/contrib/mupen64plus-win32-deps/opengl",
    "rt64/src/contrib/mupen64plus-win32-deps/SDL2-2.26.3/lib/x86",
    "rt64/src/contrib/ddspp/premake",
    "rt64/src/contrib/hlslpp/premake",
    "rt64/src/contrib/imgui/examples/libs/glfw",
    "rt64/src/contrib/plume/contrib/VulkanMemoryAllocator/bin",
    "rt64/src/contrib/plume/contrib/D3D12MemoryAllocator/bin",
    "RecompFrontend/recompui/lib/freetype-windows-binaries/demos",
    "RecompFrontend/recompui/lib/freetype-windows-binaries/release dll",
    "RecompFrontend/recompui/lib/freetype-windows-binaries/release static/vs2015-2022/win32",
]
# What the program carries prebuilt, whose source is not in the source archive (not fetched: that is a download).
MISSING_SOURCES = [
    "SDL2 2.30.3 (SDL2.dll, from SDL2-devel-2.30.3-VC.zip, which CMake fetches): its source release",
    "FreeType 2.14.1 (freetype.lib from RecompFrontend's freetype-windows-binaries, linked in): its source release",
    "dxcompiler.dll and dxil.dll (Microsoft's DirectX Shader Compiler, prebuilt in rt64): not built from source here",
]

MIT_TEXT = """Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
"""


@dataclass
class Component:
    name: str
    license: str
    # Files holding its license, under REPO (a header's leading comment is taken alone), or text written here.
    files: list[str]
    note: str = ""
    text: str = ""


L = "lib/"
RT = L + "rt64/src/contrib/"
NR = L + "N64ModernRuntime/N64Recomp/lib/"
UI = L + "RecompFrontend/recompui/lib/"
GPL = "the GNU General Public License version 3, in COPYING"
COMPONENTS = [
    Component("a2ae-recomp (this program)", "GPL-3.0", [], GPL),
    Component("N64ModernRuntime", "GPL-3.0", [], GPL),
    Component("N64Recomp-browser", "GPL-3.0", [], GPL),
    Component("RecompFrontend", "GPL-3.0", [], GPL + "; the commit built carries no license file, and upstream's "
              "later COPYING is GPL-3.0"),
    Component("xBRZ", "GPL-3.0", [], GPL),
    Component("RT64", "MIT", [L + "rt64/LICENSE"]),
    Component("N64Recomp", "MIT", [L + "N64ModernRuntime/N64Recomp/LICENSE"]),
    Component("plume", "MIT", [RT + "plume/LICENSE"]),
    Component("re-spirv", "MIT", [RT + "re-spirv/LICENSE"]),
    Component("SPIRV-Headers", "MIT-style (Khronos)", [RT + "re-spirv/external/SPIRV-Headers/LICENSE"]),
    Component("ELFIO", "MIT", [NR + "ELFIO/LICENSE.txt"]),
    Component("fmt", "MIT", [NR + "fmt/LICENSE"]),
    Component("rabbitizer", "MIT", [NR + "rabbitizer/LICENSE"]),
    Component("toml++", "MIT", [NR + "tomlplusplus/LICENSE"]),
    Component("o1heap", "MIT", [L + "N64ModernRuntime/thirdparty/o1heap/LICENSE"]),
    Component("RmlUi", "MIT", [UI + "RmlUi/LICENSE.txt", UI + "RmlUi/Include/RmlUi/Core/Containers/LICENSE.txt"]),
    Component("lunasvg", "MIT", [UI + "lunasvg/LICENSE"]),
    Component("plutovg", "MIT", [UI + "lunasvg/plutovg/LICENSE"]),
    Component("GamepadMotionHelpers", "MIT", [L + "RecompFrontend/lib/GamepadMotionHelpers/LICENSE"]),
    Component("SlotMap", "MIT", [L + "RecompFrontend/lib/SlotMap/slot_map.h"]),
    Component("JSON for Modern C++ (nlohmann)", "MIT", [], text="Copyright (c) 2013-2025 Niels Lohmann\n\n" + MIT_TEXT),
    Component("hlslpp", "MIT", [RT + "hlslpp/LICENSE"]),
    Component("ddspp", "MIT", [RT + "ddspp/LICENSE"]),
    Component("im3d", "MIT", [RT + "im3d/LICENSE"]),
    Component("Dear ImGui", "MIT", [RT + "imgui/LICENSE.txt"]),
    Component("ImPlot", "MIT", [RT + "implot/LICENSE"]),
    Component("D3D12 Memory Allocator", "MIT", [RT + "plume/contrib/D3D12MemoryAllocator/LICENSE.txt"]),
    Component("Vulkan Memory Allocator", "MIT", [RT + "plume/contrib/VulkanMemoryAllocator/LICENSE.txt"]),
    Component("volk", "MIT", [RT + "plume/contrib/volk/LICENSE.md"]),
    Component("stb", "MIT or public domain", [RT + "stb/LICENSE"]),
    Component("sljit", "BSD-2-Clause", [NR + "sljit/LICENSE"]),
    Component("xxHash", "BSD-2-Clause", [RT + "xxHash/LICENSE"]),
    Component("moodycamel::ConcurrentQueue", "BSD-2-Clause or BSL-1.0",
              [L + "N64ModernRuntime/thirdparty/concurrentqueue/concurrentqueue.h"]),
    Component("miniz", "MIT", [L + "N64ModernRuntime/thirdparty/miniz/LICENSE"],
              "rt64's copy (src/contrib/miniz) states the Unlicense at the end of miniz.h"),
    Component("Zstandard", "BSD-3-Clause", [RT + "zstd/LICENSE"]),
    Component("Native File Dialog Extended", "Zlib", [RT + "nativefiledialog-extended/LICENSE"]),
    Component("SDL2", "Zlib", ["build-live-release/_deps/sdl2-src/COPYING.txt"],
              "SDL2.dll is SDL 2.30.3's; rt64 is compiled with the headers of SDL 2.26.3 (mupen64plus-win32-deps)"),
    Component("SPIRV-Cross", "Apache-2.0", [RT + "spirv-cross/LICENSE"]),
    Component("Vulkan-Headers", "Apache-2.0 or MIT", [RT + "plume/contrib/Vulkan-Headers/LICENSE.md"]),
    Component("Mupen64Plus API headers", "GPL-2.0-or-later",
              [RT + "mupen64plus-core/LICENSES", RT + "mupen64plus-core/doc/gpl-license"],
              "only the plugin API's headers are compiled in"),
    Component("FreeType", "FTL (FreeType License)", [UI + "freetype-windows-binaries/FTL.TXT"],
              "Portions of this software are copyright (c) 2025 The FreeType Project (https://freetype.org). "
              "All rights reserved."),
    Component("utf8conv", "UNCONFIRMED", [RT + "utf8conv/utf8conv.h"],
              "Giovanni Dicanio's; the file states a copyright and no license"),
    Component("DirectX Shader Compiler (dxcompiler.dll, dxil.dll)", "UNCONFIRMED", [],
              "prebuilt Microsoft binaries in rt64 with no license file beside them: their terms are not confirmed"),
    Component("PromptFont (assets/promptfont)", "OFL-1.1", ["assets/promptfont/LICENSE.txt"]),
    Component("Noto Emoji (assets/NotoEmoji-Regular.ttf)", "UNCONFIRMED (OFL-1.1 by its publisher)", [],
              "no license file for it in the tree"),
    Component("Chiaro (assets/ChiaroNormal.otf, ChiaroBold.otf)", "PROPRIETARY", [],
              "Fontworks', all rights reserved: not to be given out; to be replaced"),
]


def git(*args: str, cwd: Path = REPO) -> bytes:
    return subprocess.run(["git", *args], cwd=cwd, capture_output=True, check=True).stdout


def license_text(component: Component) -> str:
    parts = [component.text] if component.text else []
    for name in component.files:
        path = REPO / name
        text = path.read_text(encoding="utf-8", errors="replace")
        if path.suffix in {".h", ".hpp"}:
            # A header's license is its leading comment.
            lines = text.splitlines()
            end = next((i for i, line in enumerate(lines) if line.strip() and not line.lstrip().startswith("//")),
                       len(lines))
            text = "\n".join(lines[:end]) + "\n"
        parts.append(f"--- {name}\n{text}")
    return "\n".join(parts)


def notices() -> str:
    out = ["THIRD-PARTY NOTICES for B3313LiveRecompiled", "",
           ("The program is free software under the GNU General Public License version 3 (COPYING). It is built "
            "from the components below, each under the license named. UNCONFIRMED marks terms not yet confirmed."), ""]
    for component in COMPONENTS:
        out.append(f"  {component.name}: {component.license}" + (f" ({component.note})" if component.note else ""))
    out.append("")
    for component in COMPONENTS:
        text = license_text(component)
        if text:
            out += ["=" * 79, f"{component.name}: {component.license}", "=" * 79, text]
    return "\n".join(out).replace("\r\n", "\n")


class Pack:
    """A zip being written, which keeps every file's sum and refuses one that names the home folder."""

    def __init__(self, path: Path, home: re.Pattern[bytes]) -> None:
        self.path = path
        self.home = home
        self.zip = zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=6)
        self.sums: list[str] = []
        self.named_home: list[str] = []
        self.files = 0

    def add(self, name: str, data: bytes) -> None:
        if self.home.search(data):
            self.named_home.append(name)
        self.zip.writestr(name, data)
        self.sums.append(f"{hashlib.sha256(data).hexdigest()} *{name}")
        self.files += 1

    def close(self) -> None:
        self.zip.close()


def home_pattern() -> re.Pattern[bytes]:
    """Users\\<name> or Users/<name>, in any case, as bytes and as UTF-16, for the user running this."""

    def spelled(text: str, wide: bool) -> bytes:
        return b"".join(re.escape(c.encode()) + (b"\x00" if wide else b"") for c in text)

    user = Path.home().name
    forms = [spelled("Users", wide) + (rb"[\\/]\x00" if wide else rb"[\\/]") + spelled(user, wide)
             for wide in (False, True)]
    return re.compile(rb"(?i)(?:" + b"|".join(forms) + rb")(?![a-z0-9])")


def runtime_pack(pack: Pack, top: str, assets: list[str]) -> None:
    for name in BUILT_FILES:
        pack.add(f"{top}/{name}", (BUILD / name).read_bytes())
    for name in REPO_FILES:
        pack.add(f"{top}/{name}", (REPO / name).read_bytes())
    # Empty, and git ignores it in a checkout: it makes the program keep its settings and saves in its own folder.
    pack.add(f"{top}/portable.txt", b"")
    for name in assets:
        pack.add(f"{top}/assets/{name}", (REPO / "assets" / name).read_bytes())
    pack.add(f"{top}/THIRD-PARTY-NOTICES.txt", notices().encode())
    pack.add(f"{top}/SHA256SUMS.txt", ("\n".join(line.replace(f"*{top}/", "*") for line in pack.sums) + "\n").encode())


def building_text(commit: str, pins: dict[str, str]) -> str:
    pinned = "\n".join(f"  {name}: {pin}" for name, pin in pins.items())
    missing = "\n".join(f"  {line}" for line in MISSING_SOURCES)
    return f"""Building B3313LiveRecompiled from this source

a2ae-recomp/ is the repository at commit {commit}, less the decomp's files it does not need. a2ae-recomp/lib/ holds the
libraries as the program was built from them: each at its commit,
{pinned}
with N64Recomp-browser's patches/ applied, then a2ae-recomp/runtime-patches/, then a2ae-recomp/lib-patches/ (whose
README.md says what each is for). They are patched already: CMake's configure finds the patches in and leaves them.
lib/sm64 (the decomp) is not needed and not here, nor are binaries of other platforms the build does not use.

On Windows, with Visual Studio 2022's x64 tools, LLVM's clang-cl, CMake and Ninja (tools/devenv.bat sets them up where
they are installed by default), from a2ae-recomp/:

  cmake -S . -B build-live-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl
      -DCMAKE_CXX_COMPILER=clang-cl -DA2AE_MULTIPLAYER=ON -DA2AE_LIVE=ON -DA2AE_RSP_CHECK=OFF
  ninja -C build-live-release SuperMario64Recompiled

(tools/build_a2ae.sh live-release does the same; README.md says more). CMake downloads SDL2's development release
as it configures. The program runs from a2ae-recomp/, where its assets/ and its two .toml files are.

The two .toml files, a2ae-mp.toml and syms/a2ae-mp.syms.toml, are made from the multiplayer ROM by
tools/recomp_a2ae.sh live (find_funcs.py), which also needs vanilla Super Mario 64's ROM and the decomp's symbols; they
name the ROM they were made for, and the program refuses others. RecompiledFuncsMP/rom_hash.h is the ROM's hash it
writes, the one file of RecompiledFuncsMP this build reads.

Not in this source: the prebuilt libraries' sources,
{missing}
"""


def source_archive(pack: Pack, top: str, commit: str) -> None:
    left_out = set(SOURCE_LEFT_OUT)
    with tarfile.open(fileobj=io.BytesIO(git("archive", "--format=tar", "HEAD"))) as tar:
        for member in tar:
            if member.isfile() and member.name not in left_out:
                handle = tar.extractfile(member)
                if handle is not None:
                    pack.add(f"{top}/a2ae-recomp/{member.name}", handle.read())
    pack.add(f"{top}/a2ae-recomp/RecompiledFuncsMP/rom_hash.h", (REPO / "RecompiledFuncsMP" / "rom_hash.h").read_bytes())

    pins = {}
    for project in LIB_PROJECTS:
        # Resolved: a checkout reached through a link (a junction) is not a git checkout to git.
        real = (LIB / project).resolve()
        skipped = {real / path.removeprefix(f"{project}/") for path in LIB_LEFT_OUT if path.startswith(f"{project}/")}
        pins[project] = git("rev-parse", "HEAD", cwd=real).decode().strip()
        for folder, folders, files in real.walk():
            folders[:] = sorted(f for f in folders if f != ".git" and folder / f not in skipped)
            for name in sorted(files):
                if name != ".git":
                    path = folder / name
                    pack.add(f"{top}/a2ae-recomp/lib/{project}/{path.relative_to(real).as_posix()}", path.read_bytes())
    for nested in ["rt64/src/contrib/plume", "rt64/src/contrib/hlslpp", "N64ModernRuntime/N64Recomp"]:
        pins[nested] = git("rev-parse", "HEAD", cwd=(LIB / nested).resolve()).decode().strip()

    pack.add(f"{top}/BUILDING.txt", building_text(commit, pins).encode())


def main() -> None:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else REPO / "dist"
    changed = git("status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all", "--", ".",
                  ":(exclude)lib").decode().strip()
    if changed:
        sys.exit(f"the repository has uncommitted changes; commit them first:\n{changed}")
    commit = git("rev-parse", "HEAD").decode().strip()
    name = f"B3313LiveRecompiled-{commit[:7]}"

    tracked = git("ls-files", "assets").decode().splitlines()
    assets = sorted(path.removeprefix("assets/") for path in tracked
                    if Path(path).suffix.lower() not in {".otf", ".ttf"}) + FONTS
    for font in FONTS:
        if not (REPO / "assets" / font).is_file():
            sys.exit(f"no font assets/{font}")

    out.mkdir(parents=True, exist_ok=True)
    home = home_pattern()
    runtime = Pack(out / f"{name}.zip", home)
    source = Pack(out / f"{name}-source.zip", home)
    try:
        runtime_pack(runtime, name, assets)
        source_archive(source, f"{name}-source", commit)
    finally:
        runtime.close()
        source.close()

    named_home = runtime.named_home + source.named_home
    if named_home:
        for pack in (runtime, source):
            pack.path.unlink()
        sys.exit("refused: these files name the home folder:\n  " + "\n  ".join(named_home))

    sums = [f"{hashlib.sha256(pack.path.read_bytes()).hexdigest()} *{pack.path.name}" for pack in (runtime, source)]
    (out / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n", newline="\n")
    for pack in (runtime, source):
        print(f"{pack.path}: {pack.files} files, {pack.path.stat().st_size / 1048576:.1f} MB")
    print(f"{out / 'SHA256SUMS.txt'}")
    for font in FONTS:
        if font in NOT_REDISTRIBUTABLE:
            print(f"warning: assets/{font} may not be given out: replace it (FONTS in this script)")
    print("The source lacks:")
    for line in MISSING_SOURCES:
        print(f"  {line}")


if __name__ == "__main__":
    main()
