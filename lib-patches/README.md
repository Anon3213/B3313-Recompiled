# lib-patches

This fork's edits to the `lib/` checkouts beyond the patches below them: each file is a project's whole change. The
program is built from:

1. each project at the commit this repository pins (`git ls-tree HEAD lib/`; N64Recomp, plume and hlslpp at the
   commits those pin);
2. N64Recomp-browser's `patches/<project>.patch`, which `CMakeLists.txt` applies when it configures
   (`lib/N64Recomp-browser/patches/apply.cmake`);
3. `runtime-patches/`, which `CMakeLists.txt` applies after them;
4. these, which `CMakeLists.txt` applies last, each in its project's folder (`N64Recomp.patch` in
   `lib/N64ModernRuntime/N64Recomp`), leaving one that comes out again (`git apply --reverse --check`) as it is.

So a fresh `git clone --recursive` is patched by its first configure. By hand, from a project's folder, after the two
steps above: `git apply <this folder>/<project>.patch`.

They are written by `tools/capture_lib_edits.py`, which diffs each checkout as it is against its pinned commit with
steps 2 and 3 applied: edit a checkout, then run it. It also checks that step 2's patches, applied plainly, give what
`apply.cmake` put in.

```
N64ModernRuntime.patch  librecomp/src/pi.cpp: a ROM read past the ROM's end copies only what the ROM has (A2AE reads
                        64 KB at 0x3FF0000 from its 48 MB ROM at boot).
                        ultramodern/src/input.cpp: RECOMP_LATENCY_LOG, a line at each controller poll and each
                        graphics task, in microseconds of the steady clock (with RT64's and recompinput's, below,
                        how input lag is measured); does nothing without the variable
N64Recomp.patch         src/analysis.cpp, src/recompilation.cpp: up to four bad jump-table entries followed by good
                        ones are a hole (Troll Engine keeps data in a switch's table), recorded as 0 and given no case
                        or label; used by the load-time recompiler too (src/main/live_recomp.cpp).
                        LiveRecomp/live_generator.cpp, include/recompiler/live_recompiler.h: a hook at a function's
                        entry may have the function skipped, by a byte the generator is given the address of
                        (`skip_function`; null, as upstream leaves it, and nothing changes): what the Lua mods'
                        hooks that stop the game's own code are made of (src/lua)
RecompFrontend.patch    recompinput/src/profiles.cpp: RECOMP_INPUT_SCRIPT, player 1's buttons and stick played from a
                        file, for tests with nobody at the keyboard; does nothing without the variable.
                        recompui/src/config/ui_config_tab_graphics.cpp: the Graphics API setting offers D3D12 only
                        with dxil.dll beside the program (see rt64.patch); Framerate says Original has the least
                        input lag.
                        recompinput: the pads read at the game's poll (poll_inputs, SDL_GameControllerUpdate), with
                        RECOMP_LATENCY_LOG's line of how old the main thread's last event pump was; each stick's
                        response (stick_response.h: a round deadzone, range, curve, minimum and sensitivity, set by
                        set_stick_response) in place of the per-axis apply_joystick_deadzone, the left stick's for
                        the game and the right's for get_right_analog; a trigger's and a stick's own press point
                        (set_press_thresholds) in place of the fixed axis_digital_threshold; and button glyphs by
                        the kind of controller last connected or used (set_glyph_style, note_controller_type,
                        current_glyph_style, input_types.cpp); and the device last used, the keyboard (a key, or
                        the mouse moved, clicked or scrolled) or a controller (note_input_device, last_input_device), which the menu's lists of binds follow.
                        recompui/src/config/ui_config_tab_general.cpp, ui_config_tab_sound.cpp, ui_config_tab_graphics.cpp:
                        sm64coopdx's defaults for the deadzone (16%), rumble (50%), main volume (63%) and MSAA (off);
                        joystick_deadzone named Left Stick: Deadzone
rt64.patch              src/hle/rt64_game_frame.cpp, rt64_workload_queue.cpp and .h: RT64_FRAME_STATS, the share of
                        transforms paired and the frames drawn a second, printed for tests; does nothing without the
                        variable. src/common/rt64_dynamic_libraries.cpp and .h, src/hle/rt64_application.cpp:
                        dxil.dll is optional (B3313 Recompiled gives none out, as Microsoft's licence allows no
                        redistribution); without it Direct3D 12 cannot sign the shaders compiled while the game
                        runs, so RT64 uses Vulkan, with no fallback to D3D12. src/hle/rt64_present_queue.cpp:
                        RECOMP_LATENCY_LOG, a line at each present and at each return of the swap chain's wait, in
                        microseconds of the steady clock; does nothing without the variable
```

plume and hlslpp have no edits beyond step 2. RecompFrontend's texture-pack edits are `runtime-patches/RecompFrontend-0001`.
