#include "sm64.h"
// The load-time build has no section table until it has recompiled the player's ROM (live_recomp.cpp); the
// multiplayer build's code is recompiled from its own ROM (CMakeLists.txt's A2AE_MULTIPLAYER).
#ifdef A2AE_LIVE
#include "live_recomp.hpp"

void sm64::register_overlays() {
    a2ae_live::register_sections();
}
#else
#ifdef A2AE_MULTIPLAYER
#include "../../RecompiledFuncsMP/recomp_overlays.inl"
#else
#include "../../RecompiledFuncs/recomp_overlays.inl"
#endif

#include "librecomp/overlays.hpp"

// The game's code sections, from N64Recomp's section table. The runtime maps the main segment at boot, and a2ae.toml's
// hook on main_func loads the others (the engine's, Troll Engine's and the multiplayer code's) right after, as they sit
// at fixed addresses.
void sm64::register_overlays() {
    recomp::overlays::overlay_section_table_data_t sections {
        .code_sections = section_table,
        .num_code_sections = ARRLEN(section_table),
        .total_num_sections = num_sections,
    };

    recomp::overlays::overlays_by_index_t overlays {
        .table = overlay_sections_by_index,
        .len = ARRLEN(overlay_sections_by_index),
    };

    recomp::overlays::register_overlays(sections, overlays);
}
#endif
