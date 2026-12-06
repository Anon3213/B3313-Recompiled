// This project's work at the start and end of game functions, by hooks, not by replacing the functions: a2ae.toml's
// [[patches.hook]] entries call these from inside the functions the ahead-of-time recompiler makes (at the entry, or
// before the function's one return), and the load-time recompiler calls them at the function's entry or at its return
// (live_recomp.cpp's run_hook). The game's own code runs between them, unchanged.

#include "recomp.h"

// RT64's extended display list commands (RT64's own header, which needs nothing of the game's).
#include "rt64_extended_gbi.h"

#include "sm64.h"

extern "C" void yield_self_1ms(uint8_t* rdram);

// The game's variables these read, by their addresses, which are the same in all three versions (syms/a2ae.datasyms.toml
// gives their names).
namespace {
    using sm64::game_address;

    constexpr int32_t audio_frame_count = game_address(0x80226B80); // s32, counted up by the sound thread
    constexpr int32_t display_list_head = game_address(0x8033B06C); // Gfx*, where the game writes its next command
    constexpr int32_t menu_mode = game_address(0x803314F8);         // s16: which menu is open (the pause menu...)
    constexpr int32_t dialog_id = game_address(0x80331484);         // s16: which dialog is open
    constexpr int32_t menu_state = game_address(0x80331470);        // s8: the open dialog's or menu's state
    constexpr int32_t menu_line = game_address(0x80331490);         // s8: the line the menu's cursor is on
    constexpr int32_t dialog_page = game_address(0x8033148C);       // s16: where the dialog's page starts in its text
    constexpr int32_t dialog_scroll = game_address(0x8033147C);     // s16: how far the dialog's text has scrolled
    constexpr int32_t gfx_sp_task = game_address(0x8033B068);       // the frame's graphics task, an OSTask first
} // namespace

// wait_for_audio_frames (0x80317914) takes a number of audio frames, zeroes the count of audio frames the sound
// thread has made and returns once that count has reached the number. On the console the sound thread, of higher
// priority, interrupts the game thread while it waits. ultramodern runs one game thread at a time and interrupts none,
// so the game's wait would never end.
//
// At the function's entry this hook waits instead: it gives the other threads their turns (yield_self_1ms) until the
// sound thread has made that many frames more than when it began, and then sets the function's argument to 0, so the
// game's own code zeroes the count and finds nothing more to wait for. The one difference to the console: the count
// starts again from 0 after the wait rather than standing at the number waited for.
extern "C" void a2ae_wait_for_audio_frames(uint8_t* rdram, recomp_context* ctx) {
    const auto frames = static_cast<int32_t>(ctx->r4);
    const auto start = static_cast<uint32_t>(MEM_W(0, audio_frame_count));
    // The frames made since, counted in unsigned words so that the count's wrapping around gives them all the same.
    const auto made = [rdram, start] {
        return static_cast<int32_t>(static_cast<uint32_t>(MEM_W(0, audio_frame_count)) - start);
    };
    while (made() < frames) {
        yield_self_1ms(rdram);
    }
    ctx->r4 = 0;
}

// RT64 draws frames between two of the game's by pairing each matrix of the newer frame with one of the older and
// blending the two. Told nothing, it pairs them by likeness; the text of a dialog or menu is a matrix for each letter,
// all alike, so between two frames letters were blended toward other letters ("WONDERLAND" showed as "WONDERMD").
// Around the game's drawing of its dialogs and menus these hooks put RT64's matrix group, in which RT64 pairs the
// matrices in the order they are drawn, each letter with itself. The group's id changes with whatever changes that
// order (another dialog or menu, its state, page, scroll or cursor line), so that frame is drawn as it is, not blended.
// The screen transitions (a star, a circle or Mario's head that shrinks or grows: vertices the game moves each frame
// under one matrix) are a group of their own whose vertices are blended too.
//
// Each group is preceded by gEXEnable, which has RT64 read its extended commands from then on, so these hooks need
// nothing else; it may come several times a frame. The commands go where the game writes its next one
// (gDisplayListHead), three before and one after each of the two functions: at most 64 bytes a frame more in the
// game's display list pool.

namespace {
    constexpr uint32_t mtx_modelview = 0x00; // G_MTX_MODELVIEW: the group is of the modelview matrices

    constexpr uint32_t menus_id_seed = 0x4D454E55; // "MENU"
    constexpr uint32_t transition_id = 0x5452414E; // "TRAN"

    // Writes the commands where the game writes its next display list command, and moves it past them.
    void put(uint8_t* rdram, const GfxCommand* commands, int count) {
        const int32_t head = MEM_W(0, display_list_head);
        for (int i = 0; i < count; i++) {
            MEM_W(i * 8, head) = static_cast<int32_t>(commands[i].values.word0);
            MEM_W((i * 8) + 4, head) = static_cast<int32_t>(commands[i].values.word1);
        }
        MEM_W(0, display_list_head) = head + (count * 8);
    }

    // Spreads a value's bits over the whole word, so ids made from small numbers differ in many bits.
    uint32_t spread(uint32_t h) {
        h ^= h >> 16;
        h *= 0x7FEB352DU;
        h ^= h >> 15;
        h *= 0x846CA68BU;
        h ^= h >> 16;
        return h;
    }

    // The game's halfword or byte at an address, as its bits, unsigned.
    uint32_t half_at(const uint8_t* rdram, int32_t address) {
        return static_cast<uint16_t>(MEM_H(0, address));
    }
    uint32_t byte_at(const uint8_t* rdram, int32_t address) {
        return static_cast<uint8_t>(MEM_B(0, address));
    }

    // The menus' group id: neither G_EX_ID_IGNORE (0) nor G_EX_ID_AUTO (0xFFFFFFFF).
    uint32_t menus_id(const uint8_t* rdram) {
        const uint32_t which = (half_at(rdram, menu_mode) << 16) | half_at(rdram, dialog_id);
        const uint32_t where =
            (byte_at(rdram, menu_state) << 24) | (byte_at(rdram, menu_line) << 16) | half_at(rdram, dialog_page);
        const uint32_t id =
            spread(spread(spread(menus_id_seed) ^ which) ^ where) ^ spread(half_at(rdram, dialog_scroll));
        return (id == G_EX_ID_IGNORE || id == G_EX_ID_AUTO) ? 1 : id;
    }

    void open_group(uint8_t* rdram, uint32_t id, uint32_t vertices) {
        GfxCommand commands[3];
        gEXEnable(&commands[0]);
        gEXMatrixGroupDecomposed(&commands[1], id, G_EX_PUSH, mtx_modelview, G_EX_COMPONENT_INTERPOLATE,
                                 G_EX_COMPONENT_INTERPOLATE, G_EX_COMPONENT_INTERPOLATE, G_EX_COMPONENT_INTERPOLATE,
                                 G_EX_COMPONENT_INTERPOLATE, vertices, G_EX_COMPONENT_AUTO, G_EX_ORDER_LINEAR,
                                 G_EX_EDIT_NONE, G_EX_COMPONENT_SKIP, G_EX_COMPONENT_AUTO);
        put(rdram, commands, 3);
    }

    void close_group(uint8_t* rdram) {
        GfxCommand command[1];
        gEXPopMatrixGroup(&command[0], mtx_modelview);
        put(rdram, command, 1);
    }
} // namespace

// At render_menus_and_dialogs's entry (0x802DDCA4) and before its return.
extern "C" void a2ae_menus_begin(uint8_t* rdram, recomp_context*) {
    open_group(rdram, menus_id(rdram), G_EX_COMPONENT_SKIP);
}

extern "C" void a2ae_menus_end(uint8_t* rdram, recomp_context*) {
    close_group(rdram);
}

// At render_screen_transition's entry (0x802CCBE8) and before its return.
extern "C" void a2ae_transition_begin(uint8_t* rdram, recomp_context*) {
    open_group(rdram, transition_id, G_EX_COMPONENT_INTERPOLATE);
}

extern "C" void a2ae_transition_end(uint8_t* rdram, recomp_context*) {
    close_group(rdram);
}

// Hi-res Font (src/game/hires_font.cpp) reads each frame's display list once the game has finished it.
// create_gfx_task_structure (0x80247B3C) is called after the frame's last command, its end, is written, and fills in
// the frame's graphics task; before its return the task's data_ptr (libultra's OSTask, 0x30 bytes in) is where the
// list starts.
namespace {
    constexpr int32_t task_data_ptr = 0x30;
}

extern "C" void a2ae_frame_list_done(uint8_t* rdram, recomp_context*) {
    const int32_t task = MEM_W(0, gfx_sp_task);
    sm64::scan_hires_font(rdram, static_cast<uint32_t>(MEM_W(task_data_ptr, task)));
}
