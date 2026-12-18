// The settings that are best left as they start: those that can make the game look or play wrong, each with the value that
// cannot. The menu (lua_menu/settings.inc) asks before the first switch away from that value, marks the setting while it
// is away from it, and puts it back with the panel's Reset.
#ifndef B3313_RISKY_SETTINGS_H
#define B3313_RISKY_SETTINGS_H

#include <array>
#include <cstdint>

#include "ultramodern/config.hpp"

namespace a2ae_lua::risky {
    struct Setting {
        const char* option; // its id in RecompFrontend's settings
        uint32_t safe;      // the value that cannot go wrong, which is also what a first start has
        const char* warned; // the id of the hidden General setting that keeps whether the player was asked
        const char* words;  // what can go wrong
    };

    inline constexpr std::array<Setting, 2> settings{ {
        { "rr_option", static_cast<uint32_t>(ultramodern::renderer::RefreshRate::Original), "warned_framerate",
          "B3313 runs at 30 frames a second. Any other setting draws guessed frames between the game's own, which looks smoother, but parts of Mario, "
          "the sky and snow can jump or flicker.\n\nThe game itself plays the same." },
        { "level_of_detail", 0, "warned_level_of_detail",
          "Models a level hides when far away show from farther. B3313 plays with what you see, so that may show what its "
          "authors meant to keep out of sight.\n\nThe game itself plays the same." },
    } };
} // namespace a2ae_lua::risky

#endif
