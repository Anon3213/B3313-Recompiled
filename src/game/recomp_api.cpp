// The libultra functions the game calls that N64Recomp leaves out and the runtime doesn't have, and the natives
// sm64-recomp's patches call (by a dummy address in their syms.ld that N64Recomp turns into a call by name). This
// program builds no patches (NOTES.md, "No patches"), so nothing calls the recomp_ ones; they stay as sm64-recomp has
// them.

#include "recomp.h"
#include "librecomp/addresses.hpp"
#include "librecomp/overlays.hpp"
#include "librecomp/helpers.hpp"
#include "ultramodern/config.hpp"
#include "recompui/recompui.h"
#include "sm64.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

// recomp_load_overlays(rom, ram, size): the code sections in that stretch of ROM are now at ram (patches/overlays.c).
extern "C" void recomp_load_overlays(uint8_t* rdram, recomp_context* ctx) {
    u32 rom = _arg<0, u32>(rdram, ctx);
    PTR(void) ram = _arg<1, PTR(void)>(rdram, ctx);
    u32 size = _arg<2, u32>(rdram, ctx);

    load_overlays(rom, ram, size);
}

// osMapTLB(index, pagemask, vaddr, evenpaddr, oddpaddr, asid) maps two pages of the user segment (KUSEG, addresses
// below 0x80000000), the first at vaddr, onto physical memory at evenpaddr and oddpaddr; a physical address of -1
// leaves its page unmapped. The runtime has no TLB, but it reserves KUSEG's addresses past RDRAM's
// (recomp::make_kuseg_accessible), so the mapping is made by opening those pages and copying the physical pages into
// them: what the game reads through vaddr is what the pages held when it mapped them. A write through either address
// is not seen through the other, which is enough for the game's one real mapping, the title screen's Mario head
// (Goddard's load_dynlist maps 0x04000000 onto the lists it has just loaded, reads them and unmaps them). The boot maps
// a page pair at 0 and unmaps it at once; that is copied the same way, 8 KB. osUnmapTLBAll is the runtime's, which
// does nothing: an unmapped copy stays readable, and the next mapping copies again.
extern "C" void osMapTLB_recomp(uint8_t* rdram, recomp_context* ctx) {
    uint32_t pagemask = _arg<1, uint32_t>(rdram, ctx);
    uint32_t vaddr = _arg<2, uint32_t>(rdram, ctx);
    uint32_t paddrs[2] = { _arg<3, uint32_t>(rdram, ctx), _arg<4, uint32_t>(rdram, ctx) };
    // The page mask's bits 13 to 24 give the page size, from 4 KB (none set) to 16 MB (all set).
    uint32_t page_size = (((pagemask & 0x01FFE000u) >> 1) | 0xFFFu) + 1;
    uint32_t first = vaddr & ~(2 * page_size - 1);
    for (uint32_t page = 0; page < 2; page++) {
        uint32_t paddr = paddrs[page];
        uint32_t at = first + page * page_size;
        if (paddr == 0xFFFFFFFFu) {
            continue;
        }
        if ((paddr & (page_size - 1)) != 0 || paddr >= recomp::mem_size || page_size > recomp::mem_size - paddr ||
            !recomp::make_kuseg_accessible(rdram, at, page_size)) {
            fprintf(stderr, "osMapTLB: cannot map 0x%08X onto 0x%08X (%u bytes)\n", at, paddr, page_size);
            continue;
        }
        // KSEG0's address of the physical page lies paddr past rdram; KUSEG's lies 2 GB further (recomp.h).
        std::memcpy(rdram + 0x80000000ULL + at, rdram + paddr, page_size);
    }
}

extern "C" void yield_self_1ms(uint8_t* rdram);

// recomp_yield(): for a patch that waits on another game thread. ultramodern runs one game thread at a time, so this
// hands the CPU to a ready thread of higher priority, after waiting up to 1 ms for an event (a VI, an RCP task) to
// make one ready.
extern "C" void recomp_yield(uint8_t* rdram, recomp_context* ctx) {
    yield_self_1ms(rdram);
}

// The aspect ratio the game is drawn at (patches/widescreen.c): the window's when Aspect Ratio is Expand, where RT64
// widens the view to it, and the game's own (the argument, 4:3) when it is Original or the window is narrower.
static float window_aspect_ratio(float original) {
    int width, height;
    recompui::get_window_size(width, height);
    if (ultramodern::renderer::get_graphics_config().ar_option != ultramodern::renderer::AspectRatio::Expand ||
        width <= 0 || height <= 0) {
        return original;
    }
    return std::max(static_cast<float>(width) / height, original);
}

// recomp_get_aspect_ratio(original): the aspect ratio of the screen the game draws to.
extern "C" void recomp_get_aspect_ratio(uint8_t* rdram, recomp_context* ctx) {
    _return(ctx, window_aspect_ratio(_arg<0, float>(rdram, ctx)));
}

// recomp_get_hud_aspect_ratio(original): the aspect ratio of the area HUD Placement puts the HUD in, the one RT64
// aligns the HUD's rectangles to: the game's own with Original, at most 16:9 with 16:9, the screen with Expand.
extern "C" void recomp_get_hud_aspect_ratio(uint8_t* rdram, recomp_context* ctx) {
    float original = _arg<0, float>(rdram, ctx);
    float aspect = window_aspect_ratio(original);
    switch (ultramodern::renderer::get_graphics_config().hr_option) {
        case ultramodern::renderer::HUDRatioMode::Original:
            aspect = original;
            break;
        case ultramodern::renderer::HUDRatioMode::Clamp16x9:
            aspect = std::max(std::min(aspect, 16.0f / 9.0f), original);
            break;
        default:
            break;
    }
    _return(ctx, aspect);
}

// recomp_get_screen_border(original): how many lines at the top and at the bottom of the screen the game keeps black,
// the game's own (the argument) with Aspect Ratio Original and none with Expand, where the picture fills the window
// (patches/widescreen.c).
extern "C" void recomp_get_screen_border(uint8_t* rdram, recomp_context* ctx) {
    s32 original = _arg<0, s32>(rdram, ctx);
    bool expand = ultramodern::renderer::get_graphics_config().ar_option == ultramodern::renderer::AspectRatio::Expand;
    _return<s32>(ctx, expand ? 0 : original);
}

// recomp_get_reduced_input_lag(): whether Input Lag is Reduced (patches/enhancements.c).
extern "C" void recomp_get_reduced_input_lag(uint8_t* rdram, recomp_context* ctx) {
    _return<s32>(ctx, sm64::reduced_input_lag() ? 1 : 0);
}

// recomp_get_lod_divisor(): what Level of Detail divides a level-of-detail switch's distance by, 0 for always the
// nearest model (patches/enhancements.c).
extern "C" void recomp_get_lod_divisor(uint8_t* rdram, recomp_context* ctx) {
    _return<s32>(ctx, static_cast<s32>(sm64::level_of_detail_divisor()));
}

// recomp_get_draw_distance_scale(): how many times its own drawing distance an object is drawn out to, 1 for the
// game's (patches/draw_distance.c).
extern "C" void recomp_get_draw_distance_scale(uint8_t* rdram, recomp_context* ctx) {
    _return<s32>(ctx, static_cast<s32>(sm64::draw_distance_scale()));
}
