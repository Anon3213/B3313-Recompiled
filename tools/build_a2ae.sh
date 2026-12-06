#!/usr/bin/env bash
# Builds a program of this repository with CMake and Ninja, from its own folder, wherever it is.
#
#   build_a2ae.sh live-release   the load-time program as players get it: Release, a windowed program with no console,
#                                in build-live-release/, as B3313LiveRecompiled.exe (README.md, "Building")
#   build_a2ae.sh live           the same as a development build (RelWithDebInfo, with a console for its log), in
#                                build-live/
#   build_a2ae.sh rspcheck       that one with RSPRecomp's audio microcode built in beside its interpreter, to compare
#                                the two, in build-rspcheck/, as B3313LiveRspCheck.exe (a test program only)
#   build_a2ae.sh mp             the multiplayer ROM's code recompiled ahead of time from RecompiledFuncsMP
#                                (tools/recomp_a2ae.sh mp), in build-mp/, as B3313MultiplayerRecompiled.exe
#   build_a2ae.sh                plain A2AE recompiled ahead of time from RecompiledFuncs (tools/recomp_a2ae.sh and
#                                RSPRecomp), in build/
#
# Run it with Visual Studio's x64 tools and LLVM's clang-cl on PATH (tools/devenv.bat sets them up). Configuring
# applies N64Recomp-browser's patches, runtime-patches/ and lib-patches/ to the lib/ checkouts (CMakeLists.txt). The
# configure step's output goes to <build folder>/configure.log. Options after the build's name go to CMake as they are,
# such as -DFETCHCONTENT_SOURCE_DIR_SDL2=<folder> for an SDL2 source already on the disk instead of its download.
set -euo pipefail
cd "$(dirname "$0")/.."
export CMAKE_POLICY_VERSION_MINIMUM=3.5
live=OFF check=OFF type=RelWithDebInfo
case "${1:-}" in
    mp) dir=build-mp multiplayer=ON ;;
    live) dir=build-live multiplayer=ON live=ON ;;
    live-release) dir=build-live-release multiplayer=ON live=ON type=Release ;;
    rspcheck) dir=build-rspcheck multiplayer=ON live=ON check=ON ;;
    "") dir=build multiplayer=OFF ;;
    *)
        echo "build_a2ae.sh: no build named $1" >&2
        exit 1
        ;;
esac
shift $(($# > 0))
args=(-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DA2AE_MULTIPLAYER="$multiplayer" -DA2AE_LIVE="$live"
    -DA2AE_RSP_CHECK="$check" "$@")
mkdir -p "$dir"
log="$dir/configure.log"
cmake -S . -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE="$type" "${args[@]}" > "$log" 2>&1 || {
    tail -30 "$log"
    exit 1
}
ninja -C "$dir" SuperMario64Recompiled
