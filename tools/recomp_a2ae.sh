#!/usr/bin/env bash
# Finds a B3313 ROM's functions (tools/find_funcs.py) and recompiles them, from this repository's folder, wherever it
# is.
#
#   recomp_a2ae.sh                  plain A2AE (roms/a2ae.z64, unshifted) into syms/a2ae.syms.toml and RecompiledFuncs/
#   recomp_a2ae.sh live [version]   a version's multiplayer ROM, for the load-time program: copies B3313 Extended
#                                   Multiplayer's Bee/<version>-multiplayer.z64 to roms/<version>-mp.z64, finds its
#                                   functions into syms/<version>-mp.syms.toml and writes <version>-mp.toml from
#                                   a2ae.toml (edit that, never a -mp one). The version is a2ae, v102h3 or v102h3ua;
#                                   a2ae unless named.
#   recomp_a2ae.sh mp               the same for A2AE, and recompiles it into RecompiledFuncsMP/ for the ahead-of-time
#                                   multiplayer build, which plays A2AE only
#
# Run live or mp again whenever a multiplayer ROM is built again: the programs play only the ROMs their files were made
# from. find_funcs.py writes the ROM's hashes into the syms file's [rom] table, which is copied into <version>-mp.toml,
# where CMakeLists.txt takes the program's games from, so the three cannot disagree; the load-time program refuses files
# made for another ROM than the one it was built for.
#
# What it reads, by the environment where named:
#   roms/sm64.us.z64            Super Mario 64 (USA), and syms/sm64.us.syms.toml, the decomp's symbols for it
#   tools/versions/<version>.txt  the starts the finder cannot find, and the names the configuration uses
#   B3313_MULTIPLAYER           (live, mp) B3313 Extended Multiplayer's checkout, with the version's multiplayer ROM
#                               built: Bee/<version>-multiplayer.z64 and .sym, and TrollEngine/Multiplayer's objects
#   N64RECOMP                   (plain, mp) N64Recomp's command line; build/n64recomp/N64Recomp.exe unless named
#                               (tools/build_n64recomp.sh builds it there)
# and it runs Python through uv (rabbitizer and xxhash are fetched into uv's cache).
set -uo pipefail
cd "$(dirname "$0")/.." || exit 1
mode="${1:-}"
version="${2:-a2ae}"

case "$version" in
    a2ae | v102h3 | v102h3ua) ;;
    *)
        echo "recomp_a2ae.sh: no version $version" >&2
        exit 1
        ;;
esac
if [[ $mode != live && $version != a2ae ]]; then
    echo "recomp_a2ae.sh: the ahead-of-time builds play A2AE only" >&2
    exit 1
fi

if [[ $mode == mp || $mode == live ]]; then
    multiplayer="${B3313_MULTIPLAYER:?set B3313_MULTIPLAYER to the B3313 Extended Multiplayer checkout}"
    rom="roms/$version-mp.z64"
    syms="syms/$version-mp.syms.toml"
    config="$version-mp.toml"
    funcs=RecompiledFuncsMP
    log=recomp-mp.log
    sym="$multiplayer/Bee/$version-multiplayer.sym"
    mkdir -p roms
    cp "$multiplayer/Bee/$version-multiplayer.z64" "$rom" || exit 1
    # main_func's hook loads the multiplayer code segment where the build put it, which is the version's own place.
    segment=$(awk '$2 == "mpseg_romstart" { r = $1 } $2 == "mpseg_start" { v = $1 } $2 == "mpseg_end" { e = $1 }
        END { printf "load_overlays(0x%X, (int)0x%s, 0x%X)", strtonum("0x" r), v, strtonum("0x" e) - strtonum("0x" v) }' "$sym")
    mp_args=(--multiplayer "$multiplayer/TrollEngine/Multiplayer" "$sym")
elif [[ -z $mode ]]; then
    rom=roms/a2ae.z64
    syms=syms/a2ae.syms.toml
    config=a2ae.toml
    funcs=RecompiledFuncs
    log=recomp.log
    mp_args=()
else
    echo "recomp_a2ae.sh: no mode $mode" >&2
    exit 1
fi

uv run --no-project --with rabbitizer --with xxhash python -I tools/find_funcs.py syms/sm64.us.syms.toml \
    roms/sm64.us.z64 "$rom" "$syms" "tools/versions/$version.txt" "${mp_args[@]}" || exit 1

if [[ $mode == mp || $mode == live ]]; then
    # Each line must be found, or a2ae.toml changed under the substitutions.
    written() {
        local file=$1
        shift
        for line in "$@"; do
            grep -qxF "$line" "$file" || {
                echo "$file: no line $line"
                exit 1
            }
        done
    }
    # a2ae.toml's own first comment, which describes it, is left out; the last load_overlays call of main_func's hook
    # is the multiplayer code segment's.
    {
        echo "# Written by tools/recomp_a2ae.sh from a2ae.toml, for the multiplayer ROM of B3313 $version: edit that."
        sed -e '1,/^\[input\]/{/^#/d}' \
            -e "s|^symbols_file_path = .*|symbols_file_path = \"$syms\"|" \
            -e "s|^rom_file_path = .*|rom_file_path = \"$rom\"|" \
            -e 's|^output_func_path = .*|output_func_path = "RecompiledFuncsMP"|' \
            -e "s|load_overlays(0x[0-9A-F]*, (int)0x[0-9A-F]*, 0x[0-9A-F]*); }\"$|$segment; }\"|" a2ae.toml | tr -d '\r'
        echo
        sed -n '/^# The ROM these functions are in/,/^$/p' "$syms"
    } > "$config"
    written "$config" "symbols_file_path = \"$syms\"" "rom_file_path = \"$rom\"" \
        'output_func_path = "RecompiledFuncsMP"'
    grep -qF "$segment; }\"" "$config" || {
        echo "$config: main_func's hook does not load $segment"
        exit 1
    }
    grep -qE '^xxh3 = "[0-9a-f]{16}"$' "$config" || {
        echo "$config: no [rom] table"
        exit 1
    }
fi

python -I tools/ra_returns.py "$syms" "$rom" "$config" lib/N64ModernRuntime/N64Recomp/src/symbol_lists.cpp || exit 1
python -I tools/caller_returns.py "$syms" "$rom" "$config" || exit 1
mkdir -p "$funcs"
status=0
if [[ $mode != live ]]; then
    "${N64RECOMP:-build/n64recomp/N64Recomp.exe}" "$config" > "$log" 2>&1
    status=$?
    grep -vE "^\[Info\]|^Tail call" "$log" | tail -8
    echo "N64Recomp exit $status"
fi
exit "$status"
