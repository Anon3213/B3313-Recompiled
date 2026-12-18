#ifndef __SM64_H__
#define __SM64_H__

#include <cstdint>
#include <string_view>

#include "recomp.h"

namespace sm64 {
    // This fork's own name, not upstream's: the id names the folder its settings and saves are kept in when there is no
    // portable.txt (%LOCALAPPDATA%\B3313Recompiled on Windows), and the name is its window's title and its boxes'.
    inline constexpr std::u8string_view program_id = u8"B3313Recompiled";
    inline constexpr std::string_view program_name = "B3313 Recompiled";

    // An address of the game's as the runtime's MEM_* macros take it: a register's 32 bits, signed.
    constexpr int32_t game_address(uint32_t address) {
        return static_cast<int32_t>(address);
    }

    // The game's code sections (register_overlays.cpp).
    void register_overlays();

    // The settings (config.cpp): RecompFrontend's tabs, with this program's own options on the Graphics tab.
    void init_config();

    // Hi-res Font (hires_font.cpp): set up the generated texture pack in the app folder, then turn it on or off.
    void init_hires_font();
    void set_hires_font(bool on);
    // Walks the frame's finished display list, at its address in RDRAM, for text textures not yet in the pack (the
    // hook at create_gfx_task_structure's return, src/game/hooks.cpp).
    void scan_hires_font(uint8_t* rdram, uint32_t display_list);

    // What the load-time program's view hooks draw (view_hooks.cpp): each model's detailed version out to farther, and
    // objects at the sides of a window wider than 4:3 culled to its width, as Aspect Ratio Expand shows them.
    enum class Detail : uint8_t { Original, High, Highest };
    void set_detail(Detail detail);
    void set_aspect_expanded(bool expanded);

    // The music's and the sound effects' volumes, 1 for the game's own (sound_hooks.cpp), and whether the sound goes
    // quiet while the window is not in front (main.cpp's queue_samples).
    void set_sound_gains(float music, float effects);
    void set_mute_in_background(bool mute);
    // The game's own sound mode: 0 as the save file has it, else 1 stereo, 2 mono, 3 headset (the Sound tab's Sound
    // Output). Applied by `sound_frame`, at the start of each of the game's frames.
    void set_sound_output(uint32_t choice);
    void sound_frame(uint8_t* rdram, recomp_context* ctx);

    // Each of the console's retraces: the pad rumbles while the load-time program's rumble hooks ask (rumble_hooks.cpp).
    void rumble_retrace();

    // The free camera (camera_hooks.cpp): whether it is on, whether the mouse turns it too, how fast the stick turns it across and up, 1 the usual, and
    // whether each way is turned the other way round.
    // Once a game frame, at its start: where update_camera has not run for a while, the free camera gives back the right
    // stick and the cursor.
    void camera_frame();
    // The free camera's settings (config.cpp's Camera options).
    struct FreeCamera {
        bool on = false;
        bool mouse = false;          // Mouse Look
        float speed_across = 1;      // of the usual turning speed
        float speed_up = 1;          // of the usual tilting speed
        bool invert_across = false;
        bool invert_up = false;
        bool l_centers = false;      // holding L turns the view behind Mario
        bool dpad = false;           // the D-pad turns it by eighths, snaps it, and locks its turning
        bool collision = true;       // kept out of walls, the ground and ceilings
    };
    void set_free_camera(const FreeCamera& settings);
}

#endif
