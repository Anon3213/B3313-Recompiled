#!/usr/bin/env bash
# Finds A2AE's functions (tools/find_funcs.py) and recompiles them, from this repository's folder, wherever it is.
#
#   recomp_a2ae.sh        plain A2AE (roms/a2ae.z64, unshifted) into syms/a2ae.syms.toml and RecompiledFuncs/
#   recomp_a2ae.sh mp     the multiplayer ROM: copies B3313 Extended Multiplayer's Bee/a2ae-multiplayer.z64 to
#                         roms/a2ae-mp.z64, finds its functions into syms/a2ae-mp.syms.toml, writes a2ae-mp.toml from
#                         a2ae.toml (edit that, never the -mp one), recompiles into RecompiledFuncsMP/ and writes
#                         RecompiledFuncsMP/rom_hash.h, the ROM's XXH3
#   recomp_a2ae.sh live   the same as mp but for the recompiling: what the load-time program needs (the two .toml
#                         files and rom_hash.h), with no N64Recomp
#
# Run mp or live again whenever the multiplayer ROM is built again: the programs play only the ROM their files were
# made from. find_funcs.py writes the ROM's hashes into the syms file's [rom] table, which is copied into a2ae-mp.toml
# and is where rom_hash.h's comes from, so the three cannot disagree; the load-time program refuses files made for
# another ROM than the one it was built for.
#
# What it reads, by the environment where named:
#   roms/sm64.us.z64            Super Mario 64 (USA), and syms/sm64.us.syms.toml, the decomp's symbols for it
#   B3313_MULTIPLAYER           (mp, live) B3313 Extended Multiplayer's checkout, with the multiplayer ROM built:
#                               Bee/a2ae-multiplayer.z64 and .sym, and TrollEngine/Multiplayer's objects
#   N64RECOMP                   (plain, mp) N64Recomp's command line; build/n64recomp/N64Recomp.exe unless named
#                               (tools/build_n64recomp.sh builds it there)
# and it runs Python through uv (rabbitizer and xxhash are fetched into uv's cache).
set -uo pipefail
cd "$(dirname "$0")/.."
mode="${1:-}"
extra=()
[[ -f tools/extra_starts.txt ]] && extra=(tools/extra_starts.txt)

if [[ $mode == mp || $mode == live ]]; then
    multiplayer="${B3313_MULTIPLAYER:?set B3313_MULTIPLAYER to the B3313 Extended Multiplayer checkout}"
    rom=roms/a2ae-mp.z64
    syms=syms/a2ae-mp.syms.toml
    config=a2ae-mp.toml
    funcs=RecompiledFuncsMP
    log=recomp-mp.log
    sym="$multiplayer/Bee/a2ae-multiplayer.sym"
    mkdir -p roms
    cp "$multiplayer/Bee/a2ae-multiplayer.z64" "$rom" || exit 1
    # a2ae.toml's main_func hook loads the multiplayer code segment at the place the build gave it.
    segment=$(awk '$2 == "mpseg_romstart" { r = $1 } $2 == "mpseg_start" { v = $1 } $2 == "mpseg_end" { e = $1 }
        END { printf "load_overlays(0x%X, (int)0x%s, 0x%X)", strtonum("0x" r), v, strtonum("0x" e) - strtonum("0x" v) }' "$sym")
    grep -qF "$segment" a2ae.toml || { echo "a2ae.toml's main_func hook lacks $segment"; exit 1; }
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
    roms/sm64.us.z64 "$rom" "$syms" "${extra[@]}" "${mp_args[@]}" || exit 1

if [[ $mode == mp || $mode == live ]]; then
    # Each line must be found, or a2ae.toml changed under the substitutions.
    written() {
        local file=$1; shift
        for line in "$@"; do
            grep -qxF "$line" "$file" || { echo "$file: no line $line"; exit 1; }
        done
    }
    { echo "# Written by tools/recomp_a2ae.sh mp from a2ae.toml, for the multiplayer ROM: edit that."
      sed -e 's|^symbols_file_path = .*|symbols_file_path = "syms/a2ae-mp.syms.toml"|' \
          -e 's|^rom_file_path = .*|rom_file_path = "roms/a2ae-mp.z64"|' \
          -e 's|^output_func_path = .*|output_func_path = "RecompiledFuncsMP"|' a2ae.toml | tr -d '\r'
      echo
      sed -n '/^# The ROM these functions are in/,/^$/p' "$syms"
    } > a2ae-mp.toml
    written a2ae-mp.toml 'symbols_file_path = "syms/a2ae-mp.syms.toml"' 'rom_file_path = "roms/a2ae-mp.z64"' \
        'output_func_path = "RecompiledFuncsMP"'
    grep -qE '^xxh3 = "[0-9a-f]{16}"$' a2ae-mp.toml || { echo "a2ae-mp.toml: no [rom] table"; exit 1; }
fi

python -I tools/ra_returns.py "$syms" "$rom" "$config" lib/N64ModernRuntime/N64Recomp/src/symbol_lists.cpp || exit 1
mkdir -p "$funcs"
status=0
if [[ $mode != live ]]; then
    "${N64RECOMP:-build/n64recomp/N64Recomp.exe}" "$config" > "$log" 2>&1
    status=$?
    grep -vE "^\[Info\]|^Tail call" "$log" | tail -8
    echo "N64Recomp exit $status"
fi
if [[ $status == 0 && -n $mode ]]; then
    hash=$(sed -n 's/^xxh3 = "\([0-9a-f]\{16\}\)"$/0x\1ULL/p' "$syms")
    [[ $hash == 0x*ULL ]] || { echo "$syms has no [rom] table with its xxh3"; exit 1; }
    printf '%s\n#define A2AE_MP_ROM_HASH %s\n' \
        "// XXH3 of roms/a2ae-mp.z64, the ROM RecompiledFuncsMP was recompiled from (tools/recomp_a2ae.sh mp)." \
        "$hash" > "$funcs/rom_hash.h"
fi
exit $status
