#ifndef __SM64_H__
#define __SM64_H__

#include <cstdint>
#include <string_view>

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
}

#endif
