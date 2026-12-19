"""Pack the load-time build for giving out, with the complete source it is built from (it is GPL-3).

The program and what it needs to run go in one zip, the source in another, and SHA-256 sums of both beside them.

The program is build-live-release/B3313LiveRecompiled.exe, which `tools/build_a2ae.sh live-release` builds
(Release: a windowed program with no console). Every file is picked by name: the build folder also holds files of no
use to a player (file_to_c.exe, stale libraries). This repository must have no uncommitted changes, and the program must
be built from its commit (ninja's dry run finds nothing to do), so that the program, its files and the source all come
from that commit. Packed again from the same commit and build, the zips are the same bytes.

Writes, into the output folder (dist/ in this repository unless named), where <name> is
B3313Recompiled-<version>-windows-x64 by version_string in src/main/main.cpp:
  <name>.zip         the program, its DLLs and the Visual C++ runtime's, assets, controller mappings, portable.txt,
                     the .toml files it recompiles each version's game by, COPYING, THIRD-PARTY-NOTICES.txt and
                     SHA256SUMS.txt of those
  <name>-source.zip  this repository at its commit (its build scripts in tools/ included), less the files taken from
                     the decomp it does not need (SOURCE_LEFT_OUT), the lib trees as the program was built from them
                     (patched) less binaries the build does not use (LIB_LEFT_OUT), and BUILDING.txt
  SHA256SUMS.txt     of the two zips
The source archive also holds the source releases of the prebuilt libraries the program carries (SOURCES), fetched
into dist/sources/ the first time and checked against their pinned SHA-256. It refuses to finish if a file it packed
names the home folder, and lists what the source lacks (MISSING_SOURCES).

Usage: pack_live.py [<output folder>]
"""

import hashlib
import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile
from dataclasses import dataclass
from pathlib import Path

# This repository: the folder above this script's.
REPO = Path(__file__).resolve().parent.parent
BUILD = REPO / "build-live-release"
LIB = REPO / "lib"

# The fonts the menus use, under assets/: change this list (and the names main.cpp registers) to swap one. Every one
# must be free to give out: upstream's Chiaro, Fontworks' and all rights reserved, is why Lato took its place.
FONTS = ["LatoLatin-Regular.ttf", "LatoLatin-Bold.ttf", "NotoEmoji-Regular.ttf", "promptfont/promptfont.ttf"]

PROGRAM = "B3313LiveRecompiled.exe"
# Where each version is given out, the program and its source side by side, under tag/v<version>.
RELEASES = "https://github.com/Anon3213/B3313-Recompiled/releases"
# Not dxil.dll, which the build copies beside the program: Microsoft's licence allows no redistribution of rt64's copy,
# so the program runs on Vulkan without it, and on Direct3D 12 for a player who puts Microsoft's own beside it
# (lib-patches/rt64.patch).
BUILT_FILES = [PROGRAM, "SDL2.dll", "dxcompiler.dll"]
# Each version's two .toml files, which the program recompiles that version's game by.
VERSIONS = ["a2ae", "v102h3", "v102h3ua"]
REPO_FILES = [
    "recompcontrollerdb.txt",
    *(name for version in VERSIONS for name in (f"{version}-mp.toml", f"syms/{version}-mp.syms.toml")),
    "COPYING",
]
# The Visual C++ runtime's DLLs, from Visual Studio's redistributable folder, put beside the program: the program has
# the runtime linked in (CMakeLists.txt), but the prebuilt dxcompiler.dll (and dxil.dll, if a player adds it) loads
# these, so a player needs no redistributable installed. Visual Studio's license lets a program carry them so
# ("app-local").
RUNTIME_DLLS = ["msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll"]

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
# The source releases of the libraries the program carries prebuilt, which go in the source archive's sources/ as
# they were published: the GPL's corresponding source covers them, though their own licenses ask nothing of the kind.
# Fetched into dist/sources/ the first time, and checked against the SHA-256 here.


@dataclass
class Source:
    """A library's source release, as published, pinned by its SHA-256."""

    what: str
    file: str
    url: str
    sha256: str


SOURCES = [
    Source(
        "SDL2 2.32.10, whose SDL2.dll the program carries (CMake fetches SDL2-devel-2.32.10-VC.zip)",
        "SDL2-2.32.10.tar.gz",
        "https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz",
        "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165",
    ),
    Source(
        "FreeType 2.14.1, whose freetype.lib (RecompFrontend's freetype-windows-binaries) is linked in",
        "freetype-2.14.1.tar.xz",
        "https://download.savannah.gnu.org/releases/freetype/freetype-2.14.1.tar.xz",
        "32427e8c471ac095853212a37aef816c60b42052d4d9e48230bab3bdf2936ccc",
    ),
]
SOURCES_FOLDER = REPO / "dist" / "sources"
# What the program carries prebuilt with no source to give.
MISSING_SOURCES = [
    (
        "dxcompiler.dll (Microsoft's DirectX Shader Compiler 1.7.0.4147, prebuilt in rt64): its source is "
        "https://github.com/microsoft/DirectXShaderCompiler at commit 0dc8d9060, too large to carry here"
    ),
]

MIT_TEXT = """\
Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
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
    """A part of the program, and the license it is under."""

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
    Component(
        "RecompFrontend",
        "GPL-3.0",
        [],
        GPL + "; the commit built carries no license file, and upstream's later COPYING is GPL-3.0",
    ),
    Component(
        "xBRZ",
        "GPL-3.0 with its author's exception",
        [L + "xbrz/xbrz.h", L + "xbrz/License.txt"],
        "the exception is in each of its files' leading comment",
    ),
    Component("RT64", "MIT", [L + "rt64/LICENSE"]),
    Component("N64Recomp", "MIT", [L + "N64ModernRuntime/N64Recomp/LICENSE"]),
    Component("Lua", "MIT", [], text="Copyright (C) 1994-2020 Lua.org, PUC-Rio.\n\n" + MIT_TEXT),
    Component(
        "B3313 Extended Multiplayer's font",
        "0BSD",
        [],
        "what Lua mods' text is drawn in; that project's own, and 0BSD asks for no notice",
    ),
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
    Component(
        "moodycamel::ConcurrentQueue",
        "BSD-2-Clause or BSL-1.0",
        [L + "N64ModernRuntime/thirdparty/concurrentqueue/concurrentqueue.h"],
    ),
    Component(
        "miniz",
        "MIT",
        [L + "N64ModernRuntime/thirdparty/miniz/LICENSE"],
        "rt64's copy (src/contrib/miniz) states the Unlicense at the end of miniz.h",
    ),
    Component("Zstandard", "BSD-3-Clause", [RT + "zstd/LICENSE"]),
    Component("Native File Dialog Extended", "Zlib", [RT + "nativefiledialog-extended/LICENSE"]),
    Component(
        "SDL2",
        "Zlib",
        ["build-live-release/_deps/sdl2-src/LICENSE.txt"],
        "SDL2.dll is SDL 2.32.10's; rt64 is compiled with the headers of SDL 2.26.3 (mupen64plus-win32-deps)",
    ),
    Component("SPIRV-Cross", "Apache-2.0", [RT + "spirv-cross/LICENSE"]),
    Component("Vulkan-Headers", "Apache-2.0 or MIT", [RT + "plume/contrib/Vulkan-Headers/LICENSE.md"]),
    Component(
        "Mupen64Plus API headers",
        "GPL-2.0-or-later",
        [RT + "mupen64plus-core/LICENSES", RT + "mupen64plus-core/doc/gpl-license"],
        "only the plugin API's headers are compiled in",
    ),
    Component(
        "FreeType",
        "FTL (FreeType License)",
        [UI + "freetype-windows-binaries/FTL.TXT"],
        "Portions of this software are copyright (c) 2025 The FreeType Project (https://freetype.org). "
        "All rights reserved.",
    ),
    Component(
        "utf8conv",
        "UNCONFIRMED",
        [RT + "utf8conv/utf8conv.h"],
        "Giovanni Dicanio's; the file states a copyright and no license",
    ),
    Component(
        "DirectX Shader Compiler (dxcompiler.dll)",
        "NCSA (LLVM) and MIT",
        ["third_party/DirectXShaderCompiler/LICENSE-LLVM.txt", "third_party/DirectXShaderCompiler/LICENSE-MIT.txt"],
        "the open-source compiler, prebuilt in rt64; its licenses as Microsoft's release 1.7.2212 carries them",
    ),
    Component(
        "Microsoft Visual C++ runtime (" + ", ".join(RUNTIME_DLLS) + ")",
        "Microsoft Visual Studio 2022's distributable code",
        [],
        "Visual Studio's redistributable files, carried beside the program as its license allows",
    ),
    Component("PromptFont (assets/promptfont)", "OFL-1.1", ["assets/promptfont/LICENSE.txt"]),
    Component(
        "Lato and Noto Emoji (assets/LatoLatin-*.ttf, assets/NotoEmoji-Regular.ttf)",
        "OFL-1.1",
        ["assets/FONTS-LICENSE.txt"],
        "RmlUi's copy of both fonts' license",
    ),
]


def git(*args: str, cwd: Path = REPO) -> bytes:
    """What git prints for `args` in `cwd`; raises if git fails."""
    return subprocess.run(["git", *args], cwd=cwd, capture_output=True, check=True).stdout


def license_text(component: Component) -> str:
    """The component's license, from its files or as written here, each file under its name."""
    parts = [component.text] if component.text else []
    for name in component.files:
        path = REPO / name
        text = path.read_text(encoding="utf-8", errors="replace")
        if path.suffix in {".h", ".hpp"}:
            # A header's license is its leading comment.
            lines = text.splitlines()
            end = next(
                (i for i, line in enumerate(lines) if line.strip() and not line.lstrip().startswith("//")), len(lines)
            )
            text = "\n".join(lines[:end]) + "\n"
        parts.append(f"--- {name}\n{text}")
    return "\n".join(parts)


def notices(version: str, source_zip: str) -> str:
    """THIRD-PARTY-NOTICES.txt: where the source is, every component and its license, then each license's text."""
    out = [
        "THIRD-PARTY NOTICES for B3313LiveRecompiled",
        "",
        (
            "The program is free software under the GNU General Public License version 3 (COPYING). It is built "
            "from the components below, each under the license named. UNCONFIRMED marks terms not yet confirmed."
        ),
        "",
        (
            f"Its Corresponding Source, the complete source code it is built from, is {source_zip}, given out beside "
            f"this program, at no charge, on the page of its release: {RELEASES}/tag/v{version}"
        ),
        "",
    ]
    out.extend(f"  {c.name}: {c.license}" + (f" ({c.note})" if c.note else "") for c in COMPONENTS)
    out.append("")
    for component in COMPONENTS:
        text = license_text(component)
        if text:
            out += ["=" * 79, f"{component.name}: {component.license}", "=" * 79, text]
    return "\n".join(out).replace("\r\n", "\n")


class Pack:
    """A zip being gathered, which notes every file that names the home folder.

    The zip is written whole by write, the same bytes for the same files: in the order of their names, each with the
    time given (the packed commit's), the same compression and the same permissions.
    """

    def __init__(self, path: Path, home: re.Pattern[bytes], date_time: tuple[int, int, int, int, int, int]) -> None:
        """Gather a zip to write to `path`, its files dated `date_time`, watching for `home` in what goes in."""
        self.path = path
        self.home = home
        self.date_time = date_time
        self.entries: dict[str, bytes] = {}
        self.named_home: list[str] = []

    def add(self, name: str, data: bytes) -> None:
        """Put `data` in the zip as `name`, noting whether it names the home folder."""
        if name in self.entries:
            sys.exit(f"{name} would go in {self.path.name} twice")
        if self.home.search(data):
            self.named_home.append(name)
        self.entries[name] = data

    @property
    def files(self) -> int:
        """How many files the zip holds."""
        return len(self.entries)

    def sums(self) -> list[str]:
        """Each file's SHA-256, as sha256sum prints it, in the order of their names."""
        return [f"{hashlib.sha256(data).hexdigest()} *{name}" for name, data in sorted(self.entries.items())]

    def write(self) -> None:
        """Write the zip."""
        with zipfile.ZipFile(self.path, "w") as archive:
            for name, data in sorted(self.entries.items()):
                info = zipfile.ZipInfo(name, date_time=self.date_time)
                info.compress_type = zipfile.ZIP_DEFLATED
                info.create_system = 3  # Unix, whose permissions external_attr holds: rw-r--r--
                info.external_attr = 0o644 << 16
                archive.writestr(info, data, compresslevel=6)


def home_pattern() -> re.Pattern[bytes]:
    r"""Users\<name> or Users/<name>, in any case, as bytes and as UTF-16, for the user running this."""

    def spelled(text: str, *, wide: bool) -> bytes:
        return b"".join(re.escape(c.encode()) + (b"\x00" if wide else b"") for c in text)

    user = Path.home().name
    forms = [
        spelled("Users", wide=wide) + (rb"[\\/]\x00" if wide else rb"[\\/]") + spelled(user, wide=wide)
        for wide in (False, True)
    ]
    return re.compile(rb"(?i)(?:" + b"|".join(forms) + rb")(?![a-z0-9])")


def redist_folder() -> Path:
    """Visual Studio's newest x64 folder of the Visual C++ runtime's redistributable DLLs, found by vswhere."""
    # The variable's name is as Windows spells it; Windows reads names in any case.
    program_files = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")  # noqa: SIM112
    vswhere = Path(program_files, "Microsoft Visual Studio/Installer/vswhere.exe")
    found = subprocess.run(
        [str(vswhere), "-latest", "-products", "*", "-property", "installationPath"],
        capture_output=True,
        text=True,
        check=True,
    ).stdout.strip()
    if not found:
        sys.exit("vswhere found no Visual Studio")
    folders = sorted(
        Path(found, "VC/Redist/MSVC").glob("*/x64/Microsoft.VC*.CRT"),
        key=lambda path: [int(part) for part in path.parent.parent.name.split(".") if part.isdigit()],
    )
    if not folders:
        sys.exit("no Visual C++ redistributable folder found in Visual Studio (VC/Redist/MSVC)")
    return folders[-1]


def runtime_pack(pack: Pack, top: str, assets: list[str], version: str) -> None:
    """Fill the zip players get, under the folder `top`."""
    for name in BUILT_FILES:
        pack.add(f"{top}/{name}", (BUILD / name).read_bytes())
    redist = redist_folder()
    for name in RUNTIME_DLLS:
        pack.add(f"{top}/{name}", (redist / name).read_bytes())
    for name in REPO_FILES:
        pack.add(f"{top}/{name}", (REPO / name).read_bytes())
    # Empty, and git ignores it in a checkout: it makes the program keep its settings and saves in its own folder.
    pack.add(f"{top}/portable.txt", b"")
    for name in assets:
        pack.add(f"{top}/assets/{name}", (REPO / "assets" / name).read_bytes())
    pack.add(f"{top}/THIRD-PARTY-NOTICES.txt", notices(version, f"{top}-source.zip").encode())
    sums = "\n".join(line.replace(f"*{top}/", "*") for line in pack.sums()) + "\n"
    pack.add(f"{top}/SHA256SUMS.txt", sums.encode())


def fetched(source: Source) -> bytes:
    """A source release, from dist/sources/ or downloaded there, refused unless its SHA-256 is the one pinned."""
    path = SOURCES_FOLDER / source.file
    if not path.is_file():
        SOURCES_FOLDER.mkdir(parents=True, exist_ok=True)
        print(f"downloading {source.url}")
        # Only the https addresses pinned in SOURCES are opened.
        with urllib.request.urlopen(source.url, timeout=60) as response:  # noqa: S310
            data = response.read()
        if hashlib.sha256(data).hexdigest() != source.sha256:
            sys.exit(f"{source.url} is not the file pinned (SHA-256 {source.sha256})")
        path.write_bytes(data)
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != source.sha256:
        sys.exit(f"{path} is not the file pinned (SHA-256 {source.sha256}): delete it to fetch it again")
    return data


def building_text(commit: str, pins: dict[str, str]) -> str:
    """BUILDING.txt, for the commit packed and the lib trees' commits."""
    pinned = "\n".join(f"  {name}: {pin}" for name, pin in pins.items())
    missing = "\n".join(f"  {line}" for line in MISSING_SOURCES)
    sources = "\n".join(f"  sources/{source.file}: {source.what}" for source in SOURCES)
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

(tools/build_a2ae.sh live-release does the same; BUILDING.md says more). CMake downloads SDL2's development release
as it configures. The program runs from a2ae-recomp/, where its assets/ and its .toml files are.

Each version's two .toml files, <version>-mp.toml and syms/<version>-mp.syms.toml, are made from its multiplayer ROM
by tools/recomp_a2ae.sh live <version> (find_funcs.py), which also needs vanilla Super Mario 64's ROM and the decomp's
symbols; they name the ROM they were made for, and the program refuses others. CMake takes the ROMs the program plays
from the <version>-mp.toml files' [rom] tables.

The prebuilt libraries' source releases, as published:
{sources}

Not in this source:
{missing}
"""


def source_archive(pack: Pack, top: str, commit: str) -> None:
    """Fill the source zip, under the folder `top`: the repository, the lib trees and the libraries' sources."""
    left_out = set(SOURCE_LEFT_OUT)
    with tarfile.open(fileobj=io.BytesIO(git("archive", "--format=tar", "HEAD"))) as tar:
        for member in tar:
            if member.isfile() and member.name not in left_out:
                handle = tar.extractfile(member)
                if handle is not None:
                    pack.add(f"{top}/a2ae-recomp/{member.name}", handle.read())

    pins: dict[str, str] = {}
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

    for source in SOURCES:
        pack.add(f"{top}/sources/{source.file}", fetched(source))
    pack.add(f"{top}/BUILDING.txt", building_text(commit, pins).encode())


def check_build_current() -> None:
    """Refuse to pack a program older than the source packed beside it: ninja's dry run must find nothing to build.

    The dry run only compares the files' times with what the build recorded, so it needs ninja on PATH but not the
    compilers' environment (tools/devenv.bat's).
    """
    ninja = shutil.which("ninja")
    if ninja is None:
        sys.exit("no ninja on PATH, which checks that build-live-release is built from this commit")
    dry_run = subprocess.run(
        [ninja, "-C", str(BUILD), "-n", "SuperMario64Recompiled"], capture_output=True, text=True, check=False
    )
    if dry_run.returncode != 0 or "ninja: no work to do." not in dry_run.stdout:
        sys.exit(
            "build-live-release is not built from this commit; build it first (tools/build_a2ae.sh live-release):\n"
            + dry_run.stdout
            + dry_run.stderr
        )


def main() -> None:
    """Write both zips and their sums, or nothing if a file names the home folder."""
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else REPO / "dist"
    changed = (
        git("status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all", "--", ".", ":(exclude)lib")
        .decode()
        .strip()
    )
    if changed:
        sys.exit(f"the repository has uncommitted changes; commit them first:\n{changed}")
    commit = git("rev-parse", "HEAD").decode().strip()
    version = re.search(
        r'^const std::string version_string = "([^"]+)";$',
        (REPO / "src/main/main.cpp").read_text(encoding="utf-8"),
        re.MULTILINE,
    )
    if version is None:
        sys.exit("no version_string in src/main/main.cpp")
    name = f"B3313Recompiled-{version[1]}-windows-x64"

    tracked = git("ls-files", "assets").decode().splitlines()
    assets = (
        sorted(path.removeprefix("assets/") for path in tracked if Path(path).suffix.lower() not in {".otf", ".ttf"})
        + FONTS
    )
    for font in FONTS:
        if not (REPO / "assets" / font).is_file():
            sys.exit(f"no font assets/{font}")

    check_build_current()

    home = home_pattern()
    # The commit's time, in UTC as a zip's times have no zone, so that a zip packed again is the same bytes.
    committed = time.gmtime(int(git("log", "-1", "--format=%ct", "HEAD").decode()))
    date_time = (
        committed.tm_year,
        committed.tm_mon,
        committed.tm_mday,
        committed.tm_hour,
        committed.tm_min,
        committed.tm_sec,
    )
    runtime = Pack(out / f"{name}.zip", home, date_time)
    source = Pack(out / f"{name}-source.zip", home, date_time)
    runtime_pack(runtime, name, assets, version[1])
    source_archive(source, f"{name}-source", commit)

    named_home = runtime.named_home + source.named_home
    if named_home:
        sys.exit("refused: these files name the home folder:\n  " + "\n  ".join(named_home))

    out.mkdir(parents=True, exist_ok=True)
    for pack in (runtime, source):
        pack.write()
    sums = [f"{hashlib.sha256(pack.path.read_bytes()).hexdigest()} *{pack.path.name}" for pack in (runtime, source)]
    (out / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n", newline="\n")
    for pack in (runtime, source):
        print(f"{pack.path}: {pack.files} files, {pack.path.stat().st_size / 1048576:.1f} MB")
    print(f"{out / 'SHA256SUMS.txt'}")
    print("The source lacks:")
    for line in MISSING_SOURCES:
        print(f"  {line}")


if __name__ == "__main__":
    main()
