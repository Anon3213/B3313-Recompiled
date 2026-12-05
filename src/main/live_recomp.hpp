#ifndef A2AE_LIVE_RECOMP_HPP
#define A2AE_LIVE_RECOMP_HPP

// The load-time build's recompiler (live_recomp.cpp, CMakeLists.txt's A2AE_LIVE).

#include "recomp.h"

namespace a2ae_live {
    // Registers the runtime's section table, empty until on_init fills it.
    void register_sections();
    // Recompiles the game's code from the ROM the player chose and fills the section table: the game entry's
    // on_init_callback, which the runtime calls before the game starts.
    void on_init(uint8_t* rdram, recomp_context* ctx);
}

#endif
