// The libultra functions the game calls that N64Recomp leaves out and the runtime doesn't have, and two natives
// sm64-recomp's patches called (by a dummy address in their syms.ld that N64Recomp turned into a call by name). This
// program builds no patches (NOTES.md, "No patches"), so nothing calls those two (recomp_load_overlays, recomp_yield);
// they are kept for a hook that may need them, and do no harm unused. The natives that only fed options of the patches
// (widescreen's aspect ratios and screen border, Input Lag, Level of Detail, Draw Distance) are gone with those options
// (NOTES.md, "Options left out").

#include "recomp.h"
#include "librecomp/addresses.hpp"
#include "librecomp/overlays.hpp"
#include "librecomp/helpers.hpp"

#include <cstdio>
#include <cstring>

// recomp_load_overlays(rom, ram, size): the code sections in that stretch of ROM are now at ram. Unused: sm64-recomp's
// patches/overlays.c called it as the game DMA'd a segment in; here a2ae.toml's hook on main_func loads every code
// segment at boot.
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
// make one ready. Unused: sm64-recomp's patches/audio.c called it; the hook at wait_for_audio_frames
// (src/game/hooks.cpp) calls yield_self_1ms itself.
extern "C" void recomp_yield(uint8_t* rdram, recomp_context* ctx) {
    yield_self_1ms(rdram);
}
