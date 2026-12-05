# lib-patches

The edits in the `lib/` checkouts that nothing else records. The program is built from:

1. each project at the commit this repository pins (`git ls-tree HEAD lib/`; N64Recomp, plume and hlslpp at the
   commits those pin);
2. N64Recomp-browser's `patches/<project>.patch`, which `CMakeLists.txt` applies when it configures
   (`lib/N64Recomp-browser/patches/apply.cmake`);
3. `runtime-patches/`, which `CMakeLists.txt` applies after them;
4. these, which nothing applies: they were made by hand in the checkouts. Apply each from its project's folder with
   `git apply <file>` after the two steps above (`N64Recomp.patch` in `lib/N64ModernRuntime/N64Recomp`).

They are written by `C:\b3313-recomp\tools\capture_lib_edits.py`, which diffs each checkout as it is against its
pinned commit with steps 2 and 3 applied; run it again after editing a checkout. It also checks that step 2's patches,
applied plainly, give what `apply.cmake` put in.

```
N64ModernRuntime.patch  librecomp/src/pi.cpp: a ROM read past the ROM's end copies only what the ROM has (A2AE reads
                        64 KB at 0x3FF0000 from its 48 MB ROM at boot)
N64Recomp.patch         src/analysis.cpp, src/recompilation.cpp: up to four bad jump-table entries followed by good
                        ones are a hole (Troll Engine keeps data in a switch's table), recorded as 0 and given no case
                        or label; used by the load-time recompiler too (NOTES.md, "Recompiling at load time")
RecompFrontend.patch    recompinput/src/profiles.cpp: RECOMP_INPUT_SCRIPT, player 1's buttons and stick played from a
                        file, for tests with nobody at the keyboard; does nothing without the variable
rt64.patch              src/hle/rt64_game_frame.cpp, rt64_workload_queue.cpp and .h: RT64_FRAME_STATS, the share of
                        transforms paired and the frames drawn a second, printed for tests; does nothing without the
                        variable
```

plume and hlslpp have no edits beyond step 2. RecompFrontend's texture-pack edits are `runtime-patches/RecompFrontend-0001`.
