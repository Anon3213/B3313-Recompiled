// The load-time build (CMakeLists.txt's A2AE_LIVE): the program carries none of the game's code. When the game starts,
// the code is recompiled from the player's ROM with N64Recomp's live recompiler (LiveRecomp, sljit), from the same
// function list and configuration N64Recomp is given ahead of time (the version's <version>-mp.toml and its syms file),
// and put where the ahead-of-time build's functions are: the runtime's section table, which load_overlays and every
// call by address go through.
//
// What the ahead-of-time recompiler takes from the configuration is taken here too: the renames of libultra's functions to
// the runtime's, the stubs, the ignored functions and the instruction patches. Its hooks are C text, which only the
// ahead-of-time build can compile: main_func's (the code segments, read out of its text), troll_frame_start's and
// display_and_vsync's (the frame times), and those that call src/game/hooks.cpp (wait_for_audio_frames's, the matrix
// groups around render_menus_and_dialogs and render_screen_transition, and Hi-res Font's at create_gfx_task_structure's
// return) are carried out here instead, a hook before a function's one return as a hook at its return; the others,
// checks for tests, are left out.

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// The runtime's headers first: they include Windows.h, whose CONST rabbitizer's headers (through N64Recomp's) define
// as an attribute.
#include "librecomp/game.hpp"
#include "librecomp/overlays.hpp"
#include "librecomp/sections.h"

#include "lua_api.h"

#include "ultramodern/error_handling.hpp"

#include "recompiler/context.h"
#include "recompiler/generator.h"
#include "recompiler/live_recompiler.h"
// N64Recomp's configuration reader (src/config.cpp, built into this program).
#include "config.h"
#include "fmt/format.h"
#include <toml++/toml.hpp>

#include "live_recomp.hpp"
#include "sm64.h"
#include "sm64_variables.h"

// When the frame began (main.cpp), for the frame-time hooks.
extern "C" long a2ae_frame_start;

// This project's work at the entry or return of game functions (src/game/hooks.cpp, a2ae.toml).
extern "C" void a2ae_wait_for_audio_frames(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_menus_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_menus_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_transition_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_transition_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_frame_list_done(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_level_of_detail(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_cull_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_cull_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_hud_labels_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_hud_left_labels_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_hud_right_labels_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_hud_camera_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_hud_camera_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_hud_labels_draw(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_sound_gains(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_camera_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_camera_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_rumble_explosion(uint8_t* rdram, recomp_context* ctx);

// The natives the game's code may call, by name (live_links.cmake).
extern "C" void a2ae_live_missing_native(uint8_t*, recomp_context*) {
    fprintf(stderr, "load-time recompiler: the game called a libultra function the runtime does not have\n");
    fflush(stderr);
    std::abort();
}

#define LIVE_NATIVE(name)                                                                                              \
    extern "C" void name##_recomp(uint8_t*, recomp_context*);                                                          \
    __pragma(comment(linker, "/alternatename:" #name "_recomp=a2ae_live_missing_native"))
#include "live_links.inl"
#undef LIVE_NATIVE

namespace {
    struct Named {
        const char* name;
        recomp_func_t* func;
    };

    const Named natives[] = {
#define LIVE_NATIVE(name) { #name, name##_recomp },
#include "live_links.inl"
#undef LIVE_NATIVE
    };

    // Whether fail shows its message to the player as well (show_failures).
    std::atomic<bool> failures_shown{ false };

    // It runs on the game thread while the window's and RT64's threads go on, so it leaves without the static
    // destructors std::exit would run under them.
    [[noreturn]] void fail(const std::string& message) {
        const std::string text = "load-time recompiler: " + message;
        if (failures_shown.load()) {
            ultramodern::error_handling::message_box(text.c_str()); // printed to stderr too
        } else {
            fprintf(stderr, "%s\n", text.c_str());
        }
        fflush(nullptr);
        ULTRAMODERN_QUICK_EXIT();
    }

    // Finds the static functions (jumps into the middle of a function of the same section) without generating code,
    // so that the live pass knows every function before it starts.
    class FindingGenerator final : public N64Recomp::Generator {
    public:
        void process_binary_op(const N64Recomp::BinaryOp&, const N64Recomp::InstructionContext&) const final {}
        void process_unary_op(const N64Recomp::UnaryOp&, const N64Recomp::InstructionContext&) const final {}
        void process_store_op(const N64Recomp::StoreOp&, const N64Recomp::InstructionContext&) const final {}
        void emit_function_start(const std::string&, size_t) const final {}
        void emit_function_end() const final {}
        void emit_function_call_lookup(uint32_t) const final {}
        void emit_function_call_by_register(int) const final {}
        void emit_function_call_reference_symbol(const N64Recomp::Context&, uint16_t, size_t, uint32_t) const final {}
        void emit_function_call(const N64Recomp::Context&, size_t) const final {}
        void emit_named_function_call(const std::string&) const final {}
        void emit_tail_call_start(const N64Recomp::Context&) const final {}
        void emit_goto(const std::string&) const final {}
        void emit_label(const std::string&) const final {}
        void emit_jtbl_addend_declaration(const N64Recomp::JumpTable&, int) const final {}
        void emit_branch_condition(const N64Recomp::ConditionalBranchOp&,
                                   const N64Recomp::InstructionContext&) const final {}
        void emit_branch_close() const final {}
        void emit_switch(const N64Recomp::Context&, const N64Recomp::JumpTable&, int) const final {}
        void emit_case(int, const std::string&) const final {}
        void emit_switch_error(uint32_t, uint32_t) const final {}
        void emit_switch_close() const final {}
        void emit_return(const N64Recomp::Context&, size_t) const final {}
        void emit_check_fr(int) const final {}
        void emit_check_nan(int, bool) const final {}
        void emit_cop0_status_read(int) const final {}
        void emit_cop0_status_write(int) const final {}
        void emit_cop1_cs_read(int) const final {}
        void emit_cop1_cs_write(int) const final {}
        void emit_muldiv(N64Recomp::InstrId, int, int) const final {}
        void emit_syscall(uint32_t) const final {}
        void emit_do_break(uint32_t) const final {}
        void emit_pause_self() const final {}
        void emit_trigger_event(uint32_t) const final {}
        void emit_comment(const std::string&) const final {}
    };

    // The live generator, except that a call of a function it does not generate (a libultra function the runtime
    // reimplements, an ignored one) looks the callee up by address when it runs, as a call by
    // pointer does, which finds what the section table holds there; and that every function ends in a return. A
    // function whose code runs off its end (a stub, or one cut where the next begins) returns there in C, the
    // ahead-of-time output; sljit's code would run on into the next function's.
    class LoadTimeGenerator final : public N64Recomp::Generator {
    public:
        LoadTimeGenerator(N64Recomp::LiveGenerator& live, const N64Recomp::Context& context,
                          const std::vector<bool>& by_lookup)
            : live(live), context(context), by_lookup(by_lookup) {}

        // Whether the code called a static function the search for statics did not find, which it cannot reach.
        bool met_unexpected_static() const { return unexpected_static; }

        // The game runs with the FPU's FR bit clear, where an odd float register is the upper half of the even one
        // below it (ctx->f_odd points into the even registers' upper halves). The live generator writes 64 bits for
        // lwc1 to an even register and for mov.s, where the C output writes 32: that overwrote the odd register, the
        // upper half of a double held in the pair (a double constant loaded upper word first, a callee restoring $f21
        // before $f20), and stopped Goddard's Mario head on "Non-singular matrix". mov.s is given as a 32-bit move;
        // lwc1 keeps the odd register in the odd register's own context slot, unused with FR clear, and puts it back.
        void process_binary_op(const N64Recomp::BinaryOp& op, const N64Recomp::InstructionContext& ctx) const final {
            if (op.type != N64Recomp::BinaryOpType::LW || op.output != N64Recomp::Operand::FtU32L ||
                (ctx.ft & 1) != 0) {
                live.process_binary_op(op, ctx);
                return;
            }
            N64Recomp::InstructionContext pair = ctx;
            pair.fd = ctx.ft + 1;
            pair.fs = ctx.ft + 1;
            // The odd register (through f_odd) into its own slot, the load, then the odd register back, 32 bits.
            live.process_unary_op({ N64Recomp::UnaryOpType::None, N64Recomp::Operand::Fd, N64Recomp::Operand::FsU32L },
                                  pair);
            live.process_binary_op(op, ctx);
            live.process_unary_op({ N64Recomp::UnaryOpType::None, N64Recomp::Operand::FdU32L, N64Recomp::Operand::Fs },
                                  pair);
        }
        void process_unary_op(const N64Recomp::UnaryOp& op, const N64Recomp::InstructionContext& ctx) const final {
            if (op.operation == N64Recomp::UnaryOpType::None && op.output == N64Recomp::Operand::Fd &&
                op.input == N64Recomp::Operand::Fs && (ctx.fd & 1) == 0) {
                N64Recomp::UnaryOp narrow = op;
                narrow.output = N64Recomp::Operand::FdU32L;
                live.process_unary_op(narrow, ctx);
                return;
            }
            live.process_unary_op(op, ctx);
        }
        void process_store_op(const N64Recomp::StoreOp& op, const N64Recomp::InstructionContext& ctx) const final {
            live.process_store_op(op, ctx);
        }
        void emit_function_start(const std::string& name, size_t index) const final {
            current = index;
            live.emit_function_start(name, index);
        }
        void emit_function_end() const final {
            live.emit_return(context, current);
            // Each jump table's holes (an entry of 0, analysis.cpp: data Troll Engine kept in a table, in cases the
            // game never takes) lead here, to stop the game as the C output's switch error does. The live generator has
            // no holes, so a hole is given a label of its own, at the switch's jr plus one, where no instruction is.
            for (const uint32_t jr_vram : holes) {
                live.emit_label(fmt::format("L_{:08X}", jr_vram + 1));
                live.emit_do_break(jr_vram);
                live.emit_return(context, current);
            }
            holes.clear();
            live.emit_function_end();
        }
        void emit_function_call_lookup(uint32_t addr) const final { live.emit_function_call_lookup(addr); }
        void emit_function_call_by_register(int reg) const final { live.emit_function_call_by_register(reg); }
        void emit_function_call_reference_symbol(const N64Recomp::Context& c, uint16_t section, size_t symbol,
                                                 uint32_t offset) const final {
            live.emit_function_call_reference_symbol(c, section, symbol, offset);
        }
        void emit_function_call(const N64Recomp::Context& c, size_t index) const final {
            if (by_lookup[index]) {
                live.emit_function_call_lookup(c.functions[index].vram);
            } else {
                live.emit_function_call(c, index);
            }
        }
        // A call of a static: the recompiler calls one by name even once it is a function, if it is empty (where a
        // function of no size starts, which a call never matches).
        void emit_named_function_call(const std::string& name) const final {
            const auto found = context.functions_by_name.find(name);
            if (found == context.functions_by_name.end() || by_lookup[found->second]) {
                fprintf(stderr, "load-time recompiler: a call of %s, a static function not found beforehand\n",
                        name.c_str());
                unexpected_static = true;
                return;
            }
            live.emit_function_call(context, found->second);
        }
        void emit_tail_call_start(const N64Recomp::Context& c) const final { live.emit_tail_call_start(c); }
        void emit_goto(const std::string& target) const final { live.emit_goto(target); }
        void emit_label(const std::string& label) const final { live.emit_label(label); }
        void emit_jtbl_addend_declaration(const N64Recomp::JumpTable& jtbl, int reg) const final {
            live.emit_jtbl_addend_declaration(jtbl, reg);
        }
        void emit_branch_condition(const N64Recomp::ConditionalBranchOp& op,
                                   const N64Recomp::InstructionContext& ctx) const final {
            live.emit_branch_condition(op, ctx);
        }
        void emit_branch_close() const final { live.emit_branch_close(); }
        void emit_switch(const N64Recomp::Context& c, const N64Recomp::JumpTable& jtbl, int reg) const final {
            if (std::ranges::find(jtbl.entries, 0U) == jtbl.entries.end()) {
                live.emit_switch(c, jtbl, reg);
                return;
            }
            N64Recomp::JumpTable filled = jtbl;
            std::ranges::replace(filled.entries, 0U, jtbl.jr_vram + 1);
            holes.push_back(jtbl.jr_vram);
            live.emit_switch(c, filled, reg);
        }
        void emit_case(int index, const std::string& label) const final { live.emit_case(index, label); }
        void emit_switch_error(uint32_t vram, uint32_t jtbl) const final { live.emit_switch_error(vram, jtbl); }
        void emit_switch_close() const final { live.emit_switch_close(); }
        void emit_return(const N64Recomp::Context& c, size_t index) const final { live.emit_return(c, index); }
        void emit_check_fr(int fpr) const final { live.emit_check_fr(fpr); }
        void emit_check_nan(int fpr, bool is_double) const final { live.emit_check_nan(fpr, is_double); }
        void emit_cop0_status_read(int reg) const final { live.emit_cop0_status_read(reg); }
        void emit_cop0_status_write(int reg) const final { live.emit_cop0_status_write(reg); }
        void emit_cop1_cs_read(int reg) const final { live.emit_cop1_cs_read(reg); }
        void emit_cop1_cs_write(int reg) const final { live.emit_cop1_cs_write(reg); }
        void emit_muldiv(N64Recomp::InstrId id, int reg1, int reg2) const final { live.emit_muldiv(id, reg1, reg2); }
        void emit_syscall(uint32_t vram) const final { live.emit_syscall(vram); }
        void emit_do_break(uint32_t vram) const final { live.emit_do_break(vram); }
        void emit_pause_self() const final { live.emit_pause_self(); }
        void emit_trigger_event(uint32_t index) const final { live.emit_trigger_event(index); }
        void emit_comment(const std::string& comment) const final { live.emit_comment(comment); }

    private:
        // The generator only lives within the recompiling, and holds what that owns.
        // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
        N64Recomp::LiveGenerator& live;
        const N64Recomp::Context& context;
        const std::vector<bool>& by_lookup;
        // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)
        mutable bool unexpected_static = false;
        mutable size_t current = 0;
        mutable std::vector<uint32_t> holes;
    };

    // What stays after the recompilation: the code and the section table the runtime reads.
    std::unique_ptr<N64Recomp::LiveGeneratorOutput> output;
    std::vector<SectionTableEntry> section_table;
    std::vector<std::vector<FuncEntry>> section_funcs;
    recomp_func_t* entrypoint = nullptr;
    int overlays_by_index[] = { -1 };

    // The code segments main_func's hook in the configuration loads.
    struct Segment {
        uint32_t rom;
        int32_t ram;
        uint32_t size;
    };
    std::vector<Segment> boot_segments;

    // A hook's number, and from Traced on, Traced plus a traced function's index (traced_names): it is a size_t number
    // and not a scoped enum for that.
    // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class, performance-enum-size)
    enum Hook : size_t {
        MainFunc,
        FrameStart,
        FrameEnd,
        AudioWait,
        MenusBegin,
        MenusEnd,
        TransitionBegin,
        TransitionEnd,
        FrameListDone,
        LevelOfDetail,
        CullBegin,
        CullEnd,
        HudLabelsBegin,
        HudLeftLabelsEnd,
        HudRightLabelsEnd,
        HudCameraBegin,
        HudCameraEnd,
        HudLabelsDraw,
        SoundGains,
        CameraBegin,
        CameraEnd,
        RumbleExplosion,
        // A game function hooked for Lua mods (src/lua): Lua plus its index in a2ae_lua::game_hooks().
        Lua,
        Traced = Lua + 256,
    };

    // The configuration's hooks that call src/game/hooks.cpp, by the function hooked and whether before its return.
    struct NativeHook {
        const char* func;
        bool at_return;
        Hook hook;
    };
    // clang-format off: a hook on each line
    constexpr NativeHook native_hooks[] = {
        { "wait_for_audio_frames", false, AudioWait },
        { "render_menus_and_dialogs", false, MenusBegin },
        { "render_menus_and_dialogs", true, MenusEnd },
        { "render_screen_transition", false, TransitionBegin },
        { "render_screen_transition", true, TransitionEnd },
        { "create_gfx_task_structure", true, FrameListDone },
    };
    // clang-format on

    // Hooks of this program alone, which the configuration does not name (src/game/view_hooks.cpp): placed by the
    // function's name, as the Lua layer's are, and before them.
    // clang-format off: a hook on each line
    constexpr NativeHook program_hooks[] = {
        { "geo_process_level_of_detail", false, LevelOfDetail },
        { "obj_is_in_view", false, CullBegin },
        { "obj_is_in_view", true, CullEnd },
        { "render_hud_mario_lives", false, HudLabelsBegin },
        { "render_hud_mario_lives", true, HudLeftLabelsEnd },
        { "render_hud_coins", false, HudLabelsBegin },
        { "render_hud_coins", true, HudRightLabelsEnd },
        { "render_hud_stars", false, HudLabelsBegin },
        { "render_hud_stars", true, HudRightLabelsEnd },
        { "render_hud_keys", false, HudLabelsBegin },
        { "render_hud_keys", true, HudRightLabelsEnd },
        { "render_hud_timer", false, HudLabelsBegin },
        { "render_hud_timer", true, HudRightLabelsEnd },
        { "render_hud_camera_status", false, HudCameraBegin },
        { "render_hud_camera_status", true, HudCameraEnd },
        { "render_text_labels", false, HudLabelsDraw },
        { "reclaim_notes", false, SoundGains },
        { "update_camera", false, CameraBegin },
        { "update_camera", true, CameraEnd },
        { "bhv_explosion_init", false, RumbleExplosion },
    };
    // clang-format on

    // A2AE_LIVE_TRACE: every function's entry, kept in a ring with its thread, and printed when the game's frame count
    // stops for three seconds, to find where a game that stopped is, or when the program ends by itself, as on a
    // function not found. Its value, a number over 150, is how many of each thread's calls are printed.
    struct Entry {
        std::atomic<uint32_t> thread;
        std::atomic<uint32_t> func;
    };
    constexpr size_t trace_size = 1 << 16;
    Entry trace[trace_size];
    std::atomic<size_t> trace_next{ 0 };
    std::vector<std::string> traced_names;

    // The game's variables read and written here (sm64_variables.h), as the runtime's MEM_* macros take an address.
    using sm64::game_address;
    namespace variables = sm64::variables;
    constexpr int32_t global_timer = game_address(variables::global_timer);
    constexpr int32_t current_level = game_address(variables::curr_level);
    constexpr int32_t current_area = game_address(variables::curr_area_index);
    constexpr int32_t warp_type = game_address(variables::warp_dest); // sWarpDest.type, its first byte
    constexpr int32_t level_to_start = game_address(variables::level_to_start);
    constexpr int32_t play_mode = game_address(variables::play_mode);
    constexpr int32_t current_object = game_address(variables::current_object);
    constexpr int32_t mario_object = game_address(variables::mario_object);
    constexpr int16_t play_mode_change_level = 4;

    // Prints the trace's last functions entered on each thread, the game having stopped at `frame`.
    void print_trace(int32_t frame) {
        const size_t end = trace_next.load();
        std::unordered_map<uint32_t, std::vector<uint32_t>> by_thread{};
        for (size_t i = end > trace_size ? end - trace_size : 0; i < end; i++) {
            const Entry& e = trace[i % trace_size];
            std::vector<uint32_t>& calls = by_thread[e.thread.load()];
            // One function over and over, or two in turn, is told once.
            const uint32_t func = e.func.load();
            const size_t n = calls.size();
            const bool in_turn = n >= 3 && func == calls[n - 2] && calls[n - 1] == calls[n - 3];
            if (!in_turn && (calls.empty() || calls.back() != func)) {
                calls.push_back(func);
            }
        }
        printf("load-time recompiler: the game stopped at frame %d; the last functions entered:\n", frame);
        for (auto& [thread, calls] : by_thread) {
            printf("thread %u:", thread);
            const size_t told = std::max(150, atoi(getenv("A2AE_LIVE_TRACE")));
            for (size_t i = calls.size() > told ? calls.size() - told : 0; i < calls.size(); i++) {
                printf(" %s", traced_names[calls[i]].c_str());
            }
            printf("\n");
        }
        fflush(stdout);
    }

    // The game's memory, for print_end.
    const uint8_t* traced_rdram = nullptr;

    // Prints the trace as the program ends, with the object the game was updating and Mario's.
    void print_end() {
        static std::atomic<bool> printed{ false };
        if (traced_rdram == nullptr || printed.exchange(true)) {
            return;
        }
        const uint8_t* rdram = traced_rdram;
        const int32_t object = MEM_W(0, current_object);
        printf("load-time recompiler: the program is ending; gMarioObject %08X, gCurrentObject %08X",
               static_cast<uint32_t>(MEM_W(0, mario_object)), static_cast<uint32_t>(object));
        if (object < 0 && object >= static_cast<int32_t>(0x80000000) && object < static_cast<int32_t>(0x80800000)) {
            printf(" (behavior %08X, script at %08X)", static_cast<uint32_t>(MEM_W(0x20C, object)),
                   static_cast<uint32_t>(MEM_W(0x1CC, object)));
        }
        putchar(10);
        print_trace(MEM_W(0, global_timer));
    }

    void watch_frames(const uint8_t* rdram) {
        int32_t last = -1;
        int still = 0;
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const int32_t now = MEM_W(0, global_timer);
            still = now == last ? still + 1 : 0;
            last = now;
            if (still == 3) {
                print_trace(now);
            }
        }
    }

    // As the configuration's hooks on main_func, troll_frame_start and display_and_vsync (a2ae.toml), whose words these
    // are but for the slow frames printed, and its hooks that call src/game/hooks.cpp.
    void run_hook(uint8_t* rdram, recomp_context* ctx, size_t hook) {
        // Only a Lua hook has its function skipped, and the generated code looks after every entry hook.
        a2ae_lua::clear_skip();
        if (hook >= Traced) {
            const size_t at = trace_next.fetch_add(1);
            trace[at % trace_size].thread.store(GetCurrentThreadId());
            trace[at % trace_size].func.store(static_cast<uint32_t>(hook - Traced));
            return;
        }
        if (hook >= Lua) {
            a2ae_lua::run_game_hook(rdram, ctx, hook - Lua);
            return;
        }
        switch (hook) {
        case AudioWait: a2ae_wait_for_audio_frames(rdram, ctx); break;
        case MenusBegin: a2ae_menus_begin(rdram, ctx); break;
        case MenusEnd: a2ae_menus_end(rdram, ctx); break;
        case TransitionBegin: a2ae_transition_begin(rdram, ctx); break;
        case TransitionEnd: a2ae_transition_end(rdram, ctx); break;
        case FrameListDone: a2ae_frame_list_done(rdram, ctx); break;
        case LevelOfDetail: a2ae_level_of_detail(rdram, ctx); break;
        case CullBegin: a2ae_cull_begin(rdram, ctx); break;
        case CullEnd: a2ae_cull_end(rdram, ctx); break;
        case HudLabelsBegin: a2ae_hud_labels_begin(rdram, ctx); break;
        case HudLeftLabelsEnd: a2ae_hud_left_labels_end(rdram, ctx); break;
        case HudRightLabelsEnd: a2ae_hud_right_labels_end(rdram, ctx); break;
        case HudCameraBegin: a2ae_hud_camera_begin(rdram, ctx); break;
        case HudCameraEnd: a2ae_hud_camera_end(rdram, ctx); break;
        case HudLabelsDraw: a2ae_hud_labels_draw(rdram, ctx); break;
        case SoundGains: a2ae_sound_gains(rdram, ctx); break;
        case CameraBegin: a2ae_camera_begin(rdram, ctx); break;
        case CameraEnd: a2ae_camera_end(rdram, ctx); break;
        case RumbleExplosion: a2ae_rumble_explosion(rdram, ctx); break;
        case MainFunc:
            for (const Segment& segment : boot_segments) {
                load_overlays(segment.rom, segment.ram, segment.size);
            }
            break;
        case FrameStart: {
            sm64::camera_frame();
            sm64::sound_frame(rdram, ctx);
            a2ae_lua::run_frame(rdram, ctx);
            a2ae_frame_start = clock();
            static int started;
            static int frames;
            if (started == 0) {
                const char* level = getenv("A2AE_START_LEVEL");
                if (level == nullptr) {
                    started = 1;
                } else if (MEM_H(0, current_level) > 1 && ++frames > 60) {
                    // A level is started as the file select starts one, once the game is past its menus.
                    int16_t number = 0;
                    std::from_chars(level, level + strlen(level), number);
                    MEM_B(0, warp_type) = 0;
                    MEM_H(0, level_to_start) = number;
                    MEM_H(0, play_mode) = play_mode_change_level;
                    started = 1;
                }
            }
            break;
        }
        case FrameEnd: {
            // Unlike the configuration's hook, at most slow_frames_printed slow frames are printed in each 5 s, which
            // counts them all: on a slow PC every frame may be one, and the log the multiplayer panel keeps would grow
            // by a line for each.
            constexpr int slow_frames_printed = 5;
            static long first;
            static long last;
            static long prev;
            static int frames;
            static int late;
            static long longest;
            frames++;
            const long now = clock();
            if (first == 0) {
                first = now;
            }
            if (prev != 0) {
                const long took = now - prev;
                longest = std::max(took, longest);
                if (took > 45 && ++late <= slow_frames_printed) {
                    printf("slow frame at %.2f s: %ld ms, the game's work %ld ms, level %d area %d\n",
                           (now - first) / 1000.0, took, now - a2ae_frame_start, MEM_H(0, current_level),
                           MEM_H(0, current_area));
                }
            }
            prev = now;
            if (now - last >= 5000) {
                printf("game frames per second: %.1f, longest %ld ms, %d over 45 ms\n", frames * 1000.0 / (now - last),
                       longest, late);
                fflush(nullptr);
                last = now;
                frames = 0;
                late = 0;
                longest = 0;
            }
            break;
        }
        default: break; // Traced and those after it, taken above
        }
    }

    // As N64Recomp's main.cpp prepares a context read from a symbols file for its configuration.
    void prepare(N64Recomp::Context& context, const N64Recomp::Config& config) {
        const auto rename = [&context](size_t index, const std::string& name) {
            N64Recomp::Function& func = context.functions[index];
            context.functions_by_name.erase(func.name);
            func.name = name;
            context.functions_by_name[func.name] = index;
        };
        for (size_t index = 0; index < context.functions.size(); index++) {
            N64Recomp::Function& func = context.functions[index];
            if (N64Recomp::reimplemented_funcs.contains(func.name)) {
                rename(index, func.name + "_recomp");
                func.reimplemented = true;
                func.ignored = true;
            } else if (N64Recomp::ignored_funcs.contains(func.name)) {
                rename(index, func.name + "_recomp");
                func.ignored = true;
            } else if (N64Recomp::renamed_funcs.contains(func.name)) {
                rename(index, func.name + "_recomp");
                func.ignored = false;
            }
        }
        const auto named = [&context](const std::string& name, const char* what) -> N64Recomp::Function& {
            const auto found = context.functions_by_name.find(name);
            if (found == context.functions_by_name.end()) {
                fail(std::string{ what } + " " + name + " is in no function");
            }
            return context.functions[found->second];
        };
        for (const std::string& name : config.stubbed_funcs) {
            named(name, "stub").stubbed = true;
        }
        for (const std::string& name : config.ignored_funcs) {
            named(name, "ignored function").ignored = true;
        }
        for (const N64Recomp::InstructionPatch& patch : config.instruction_patches) {
            N64Recomp::Function& func = named(patch.func_name, "instruction patch's function");
            const size_t index = (static_cast<uint32_t>(patch.vram) - func.vram) / sizeof(uint32_t);
            if (index >= func.words.size()) {
                fail("an instruction patch lies outside " + func.name);
            }
            func.words[index] = byteswap(patch.value);
        }
    }

    // Where the static at `vram` ends: at the first function at or after it, as N64Recomp's main.cpp has it (a static
    // where a function of no size starts is empty), or at the next static known, or at the section's end.
    uint32_t static_end(const N64Recomp::Section& section, const std::vector<uint32_t>& section_starts,
                        const std::set<uint32_t>& known, uint32_t vram) {
        uint32_t end = section.ram_addr + section.size;
        const auto after = std::ranges::lower_bound(section_starts, vram);
        if (after != section_starts.end()) {
            end = *after;
        }
        for (const uint32_t other : known) {
            if (other > vram && other < end) {
                end = other;
            }
        }
        return end;
    }

    // As N64Recomp's main.cpp makes a function of each static it found, and finds the statics those call in turn.
    size_t add_statics(N64Recomp::Context& context) {
        FindingGenerator finder{};
        std::vector<std::vector<uint32_t>> statics(context.sections.size());
        std::ostringstream unused{};
        const size_t original_count = context.functions.size();
        for (size_t index = 0; index < original_count; index++) {
            const N64Recomp::Function& func = context.functions[index];
            if ((!func.ignored && !func.words.empty()) &&
                (!N64Recomp::recompile_function_custom(finder, context, index, unused, statics, false))) {
                fail("could not read " + func.name);
            }
        }
        for (size_t section_index = 0; section_index < context.sections.size(); section_index++) {
            const N64Recomp::Section& section = context.sections[section_index];
            std::vector<uint32_t> section_starts = section.function_addrs;
            std::ranges::sort(section_starts);
            std::set<uint32_t> known{ statics[section_index].begin(), statics[section_index].end() };
            std::vector<uint32_t> pending{ known.begin(), known.end() };
            for (size_t next = 0; next < pending.size(); next++) {
                const uint32_t vram = pending[next];
                const uint32_t end = static_end(section, section_starts, known, vram);
                const uint32_t rom = vram - section.ram_addr + section.rom_addr;
                const auto* words = reinterpret_cast<const uint32_t*>(context.rom.data() + rom);
                const size_t index = context.functions.size();
                char name_text[32];
                snprintf(name_text, sizeof(name_text), "static_%zu_%08X", section_index, vram);
                const std::string name{ name_text };
                context.functions.emplace_back(vram, rom, std::vector<uint32_t>(words, words + ((end - vram) / 4)),
                                               name, static_cast<uint16_t>(section_index), false);
                context.functions_by_vram[vram].push_back(index);
                context.functions_by_name[name] = index;
                context.section_functions[section_index].push_back(index);
                const size_t before = statics[section_index].size();
                if (!N64Recomp::recompile_function_custom(finder, context, index, unused, statics, false)) {
                    fail("could not read " + name);
                }
                for (size_t found = before; found < statics[section_index].size(); found++) {
                    if (known.insert(statics[section_index][found]).second) {
                        pending.push_back(statics[section_index][found]);
                    }
                }
            }
        }
        return context.functions.size() - original_count;
    }

    recomp_func_t* native_named(const std::string& name) {
        for (const Named& native : natives) {
            if (name == std::string{ native.name } + "_recomp") {
                return native.func;
            }
        }
        return nullptr;
    }

    // The configuration's hook on `hook`'s function that src/game/hooks.cpp carries out, if it is one.
    const NativeHook* native_hook_for(const N64Recomp::FunctionTextHook& hook) {
        const NativeHook* native = nullptr;
        for (const NativeHook& known : native_hooks) {
            if (hook.func_name == known.func && (hook.before_vram != 0) == known.at_return) {
                native = &known;
            }
        }
        return native;
    }

    // Whether the instruction in a hooked return's delay slot changes nothing src/game/hooks.cpp's return hooks see,
    // which here run after it and ahead of time before it: a nop, or the stack pointer's restore (addiu $sp, $sp, n,
    // create_gfx_task_structure's), as those hooks read the game's memory and neither registers nor the stack frame.
    bool slot_unseen_by_hook(uint32_t word) {
        return word == 0 || (word & 0xFFFF0000U) == 0x27BD0000U;
    }

    // Stops unless the hook is before the function's one jr $ra, whose delay slot its hook does not see: a hook run at
    // each return here runs before that one instruction ahead of time.
    void check_before_one_return(const N64Recomp::Function& func, const N64Recomp::FunctionTextHook& hook) {
        size_t returns = 0;
        std::optional<size_t> hooked;
        for (size_t i = 0; i < func.words.size(); i++) {
            if (byteswap(func.words[i]) == 0x03E00008U) {
                returns++;
                if (func.vram + (i * 4) == static_cast<uint32_t>(hook.before_vram)) {
                    hooked = i;
                }
            }
        }
        if (returns != 1 || !hooked.has_value()) {
            fail("the hook on " + hook.func_name + " is not before its one return");
        }
        if (*hooked + 1 >= func.words.size() || !slot_unseen_by_hook(byteswap(func.words[*hooked + 1]))) {
            fail("the hook on " + hook.func_name +
                 " is before a return whose delay slot is neither a nop nor the stack pointer's restore: it would run "
                 "before the hook here and after it ahead of time");
        }
    }

    // The code segments main_func's hook loads, read out of its text: load_overlays(rom, (int)ram, size) calls.
    void read_boot_segments(const std::string& text) {
        static const std::regex call{
            R"(load_overlays\((0x[0-9A-Fa-f]+), \(int\)(0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+)\))"
        };
        for (std::sregex_iterator it{ text.begin(), text.end(), call }, end; it != end; ++it) {
            boot_segments.push_back({
                static_cast<uint32_t>(std::stoul((*it)[1], nullptr, 16)),
                static_cast<int32_t>(std::stoul((*it)[2], nullptr, 16)),
                static_cast<uint32_t>(std::stoul((*it)[3], nullptr, 16)),
            });
        }
    }

    // The hooks the configuration has as C text, carried out here: by function index, the hook run at its entry and
    // the hook run at its return.
    // NOLINTNEXTLINE(bugprone-exception-escape): its move may throw only as MSVC's unordered_map's may, never in use.
    struct Hooks {
        std::unordered_map<size_t, size_t> entry;
        std::unordered_map<size_t, size_t> at_return;
    };

    Hooks read_hooks(const N64Recomp::Config& config, const N64Recomp::Context& context) {
        Hooks hooks{};
        for (const N64Recomp::FunctionTextHook& hook : config.function_hooks) {
            const auto found = context.functions_by_name.find(hook.func_name);
            if (found == context.functions_by_name.end()) {
                fail("the configuration hooks " + hook.func_name + ", a function the syms file does not name");
            }
            const size_t index = found->second;
            const NativeHook* native = native_hook_for(hook);
            if (native != nullptr && native->at_return) {
                check_before_one_return(context.functions[index], hook);
                hooks.at_return[index] = native->hook;
            } else if (native != nullptr) {
                hooks.entry[index] = native->hook;
            } else if (hook.func_name == "main_func" && hook.before_vram == 0) {
                read_boot_segments(hook.text);
                hooks.entry[index] = MainFunc;
            } else if (hook.func_name == "troll_frame_start" && hook.before_vram == 0) {
                hooks.entry[index] = FrameStart;
            } else if (hook.func_name == "display_and_vsync" && hook.before_vram == 0) {
                hooks.entry[index] = FrameEnd;
            } else {
                printf("load-time recompiler: leaves out the hook on %s\n", hook.func_name.c_str());
            }
        }
        if (boot_segments.empty()) {
            fail("main_func's hook loads no code segments");
        }
        return hooks;
    }

    // This program's own hooks that the configuration does not name, on each function this ROM's syms name.
    void add_program_hooks(const N64Recomp::Context& context, Hooks& hooks) {
        for (const NativeHook& hook : program_hooks) {
            const auto found = context.functions_by_name.find(hook.func);
            if (found == context.functions_by_name.end()) {
                printf("load-time recompiler: no %s here, so it is not hooked\n", hook.func);
                continue;
            }
            auto& hooked = hook.at_return ? hooks.at_return : hooks.entry;
            if (!hooked.emplace(found->second, hook.hook).second) {
                fail(std::string{ hook.func } + " is hooked twice by this program");
            }
        }
    }

    // The game functions Lua mods are called from (src/lua): each that this ROM's syms name gets its hook, unless
    // the function has one of this program's own there already.
    void add_lua_hooks(const N64Recomp::Context& context, Hooks& hooks) {
        const std::span<const a2ae_lua::GameHook> wanted = a2ae_lua::game_hooks();
        for (size_t id = 0; id < wanted.size(); id++) {
            const auto found = context.functions_by_name.find(wanted[id].func);
            if (found == context.functions_by_name.end()) {
                continue;
            }
            auto& hooked = wanted[id].at_return ? hooks.at_return : hooks.entry;
            if (!hooked.emplace(found->second, Lua + id).second) {
                printf("load-time recompiler: %s is hooked already, so Lua mods are not called there\n",
                       wanted[id].func);
            }
        }
    }

    // Where each function the syms name is, for Lua mods' calls of the game's functions.
    std::unordered_map<std::string, int32_t> function_addresses;

    // Which functions are called by address: those the runtime supplies. A static is made even when empty, as ahead
    // of time, where it returns at once.
    std::vector<bool> called_by_lookup(const N64Recomp::Context& context, size_t statics) {
        std::vector<bool> by_lookup(context.functions.size());
        const size_t first_static = context.functions.size() - statics;
        for (size_t index = 0; index < context.functions.size(); index++) {
            const N64Recomp::Function& func = context.functions[index];
            by_lookup[index] = func.ignored || (func.words.empty() && index < first_static);
        }
        return by_lookup;
    }

    // A2AE_LIVE_DIAGNOSE: each function alone, with every call by address, to name those sljit cannot generate.
    void name_functions_not_generated(const N64Recomp::Context& context, const N64Recomp::LiveGeneratorInputs& inputs,
                                      const std::vector<bool>& by_lookup) {
        const std::vector<bool> all_by_lookup(context.functions.size(), true);
        std::vector<std::vector<uint32_t>> no_statics(context.sections.size());
        size_t bad = 0;
        for (size_t index = 0; index < context.functions.size(); index++) {
            if (by_lookup[index]) {
                continue;
            }
            N64Recomp::LiveGenerator one{ context.functions.size(), inputs };
            LoadTimeGenerator alone{ one, context, all_by_lookup };
            std::ostringstream unused{};
            const bool read = N64Recomp::recompile_function_custom(alone, context, index, unused, no_statics, false);
            const N64Recomp::LiveGeneratorOutput made = one.finish();
            if (!read || !made.good) {
                printf("load-time recompiler: cannot generate %s (0x%08X, %zu words)\n",
                       context.functions[index].name.c_str(), context.functions[index].vram,
                       context.functions[index].words.size());
                bad++;
            }
        }
        printf("load-time recompiler: %zu functions cannot be generated\n", bad);
        fflush(stdout);
    }

    // Generates every function not called by address into `live`, and gives how many.
    size_t generate_functions(N64Recomp::LiveGenerator& live, const N64Recomp::Context& context,
                              const std::vector<bool>& by_lookup) {
        LoadTimeGenerator generator{ live, context, by_lookup };
        std::vector<std::vector<uint32_t>> no_statics(context.sections.size());
        size_t generated = 0;
        for (size_t index = 0; index < context.functions.size(); index++) {
            if (by_lookup[index]) {
                continue;
            }
            std::ostringstream unused{};
            if (!N64Recomp::recompile_function_custom(generator, context, index, unused, no_statics, false) ||
                generator.met_unexpected_static()) {
                fail("could not recompile " + context.functions[index].name);
            }
            generated++;
        }
        return generated;
    }

    // The section table, as N64Recomp writes it ahead of time (recomp_overlays.inl), pointing at the code made now, and
    // the game's entrypoint in it.
    void fill_section_table(const N64Recomp::Context& context, const std::vector<bool>& by_lookup, int32_t entry) {
        section_funcs.assign(context.sections.size(), {});
        section_table.clear();
        for (size_t section_index = 0; section_index < context.sections.size(); section_index++) {
            const N64Recomp::Section& section = context.sections[section_index];
            for (const size_t index : context.section_functions[section_index]) {
                const N64Recomp::Function& func = context.functions[index];
                recomp_func_t* pointer = nullptr;
                if (func.ignored) {
                    // The runtime's, if it has one (the ahead-of-time build calls an ignored function by its name).
                    pointer = native_named(func.name);
                } else if (!by_lookup[index]) {
                    pointer = output->functions[index];
                }
                if (pointer == nullptr) {
                    continue; // ignored: the ahead-of-time table leaves it out too
                }
                section_funcs[section_index].push_back({
                    pointer,
                    func.vram - section.ram_addr,
                    static_cast<uint32_t>(func.reimplemented ? 0 : func.words.size() * 4),
                });
                // Compared as the same 32 bits, both as the runtime holds addresses: std::cmp_equal would take
                // 0x80246000 and its signed self for two numbers and never find the entrypoint.
                if (func.rom == 0x1000 && sm64::game_address(func.vram) == entry) {
                    entrypoint = pointer;
                }
            }
            section_table.push_back({
                section.rom_addr,
                section.ram_addr,
                section.size,
                section_funcs[section_index].data(),
                section_funcs[section_index].size(),
                nullptr,
                0,
                section_index,
            });
        }
        if (entrypoint == nullptr) {
            fail("no function at the entrypoint");
        }
    }

    // The XXH3 of the ROM a file says it was made for: its [rom] table's xxh3, 16 hex digits (tools/find_funcs.py
    // writes it into the syms file, tools/recomp_a2ae.sh copies it into <version>-mp.toml). Nothing if it says none or
    // cannot be read.
    std::optional<uint64_t> made_for(const std::filesystem::path& path) {
        try {
            toml::table file = toml::parse_file(path.u8string());
            std::optional<std::string> text = file["rom"]["xxh3"].value<std::string>();
            uint64_t hash = 0;
            if (!text.has_value() || text->size() != 16) {
                return std::nullopt;
            }
            auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), hash, 16);
            if (error != std::errc{} || end != text->data() + text->size()) {
                return std::nullopt;
            }
            return hash;
        } catch (const toml::parse_error&) {
            return std::nullopt;
        }
    }
} // namespace

namespace a2ae_live {
    void show_failures(bool shown) {
        failures_shown.store(shown);
    }

    std::string check_configuration(const char* path, uint64_t rom_hash) {
        N64Recomp::Config config{ path };
        if (!config.good()) {
            return std::string{ "cannot read the configuration " } + path +
                   ", which it reads from the folder holding its assets";
        }
        for (std::filesystem::path file : { std::filesystem::path{ path }, config.symbols_file_path }) {
            std::optional<uint64_t> hash = made_for(file);
            file.make_preferred();
            if (!hash.has_value()) {
                return file.string() +
                       " does not say which ROM it was made for: it is not this program's file, or older than it";
            }
            if (*hash != rom_hash) {
                return fmt::format("{} was made for another ROM (XXH3 {:016x}) than this program (XXH3 {:016x}): the "
                                   "program and its .toml files must come from the same build",
                                   file.string(), *hash, rom_hash);
            }
        }
        return {};
    }

    // The section table starts empty: there is nothing to put in it before the ROM is read.
    void register_sections() {
        recomp::overlays::register_overlays(
            { .code_sections = nullptr, .num_code_sections = 0, .total_num_sections = 0 },
            { .table = overlays_by_index, .len = 1 });
    }

    void on_init(const char* config_path, uint8_t* rdram, recomp_context*) {
        using clock = std::chrono::steady_clock;
        const auto start = clock::now();
        const auto seconds = [](clock::time_point from) {
            return std::chrono::duration<double>(clock::now() - from).count();
        };

        // check_configuration, at the program's start, made sure that it is the ROM's.
        N64Recomp::Config config{ config_path };
        if (!config.good()) {
            fail(std::string{ "cannot read the configuration " } + config_path);
        }
        const std::span<const uint8_t> rom = recomp::get_rom();
        N64Recomp::Context context{};
        if (!N64Recomp::Context::from_symbol_file(config.symbols_file_path,
                                                  std::vector<uint8_t>(rom.begin(), rom.end()), context, true)) {
            fail("cannot read the functions in " + config.symbols_file_path.string());
        }
        N64Recomp::live_recompiler_init();
        prepare(context, config);

        Hooks hooks = read_hooks(config, context);
        add_program_hooks(context, hooks);
        add_lua_hooks(context, hooks);
        for (const N64Recomp::Function& func : context.functions) {
            function_addresses.emplace(func.name, static_cast<int32_t>(func.vram));
        }

        const auto finding = clock::now();
        const size_t statics = add_statics(context);
        const double finding_seconds = seconds(finding);

        if (getenv("A2AE_LIVE_TRACE") != nullptr) {
            for (size_t index = 0; index < context.functions.size(); index++) {
                traced_names.push_back(context.functions[index].name);
                hooks.entry.emplace(index, Traced + index);
            }
            std::thread{ watch_frames, rdram }.detach();
            // A game that ends on a function not found (the runtime's assert, which aborts, or its exit) says
            // how it came there. printf in a signal's handler is no rule kept, and good enough for a test.
            traced_rdram = rdram;
            signal(SIGABRT, [](int) { print_end(); });
            atexit(print_end);
        }
        const std::vector<bool> by_lookup = called_by_lookup(context, statics);

        const auto generating = clock::now();
        const N64Recomp::LiveGeneratorInputs inputs{
            .base_event_index = 0,
            .cop0_status_write = cop0_status_write,
            .cop0_status_read = cop0_status_read,
            .switch_error = switch_error,
            .do_break = do_break,
            .get_function = get_function,
            .syscall_handler = nullptr,
            .pause_self = pause_self,
            .trigger_event = nullptr,
            .reference_section_addresses = nullptr,
            .local_section_addresses = nullptr,
            .run_hook = run_hook,
            .entry_func_hooks = std::move(hooks.entry),
            .return_func_hooks = std::move(hooks.at_return),
            .original_section_indices = {},
            .skip_function = a2ae_lua::skip_function(),
        };
        if (getenv("A2AE_LIVE_DIAGNOSE") != nullptr) {
            name_functions_not_generated(context, inputs, by_lookup);
        }
        N64Recomp::LiveGenerator live{ context.functions.size(), inputs };
        const size_t generated = generate_functions(live, context, by_lookup);
        const double generating_seconds = seconds(generating);
        const auto finishing = clock::now();
        output = std::make_unique<N64Recomp::LiveGeneratorOutput>(live.finish());
        if (!output->good) {
            fail("sljit could not generate the code");
        }
        const double finishing_seconds = seconds(finishing);

        fill_section_table(context, by_lookup, config.entrypoint);
        recomp::overlays::register_overlays(
            {
                .code_sections = section_table.data(),
                .num_code_sections = section_table.size(),
                .total_num_sections = section_table.size(),
            },
            { .table = overlays_by_index, .len = 1 });
        // As the runtime's init did before this was here to fill the table.
        recomp::overlays::init_overlays();
        load_overlays(0x1000, config.entrypoint, 1024 * 1024);

        printf(
            "load-time recompiler: %zu functions (%zu statics) recompiled in %.2f s: reading %.2f s, statics %.2f s, "
            "generating %.2f s, sljit %.2f s, %.1f MB of code\n",
            generated, statics, seconds(start),
            seconds(start) - finding_seconds - generating_seconds - finishing_seconds, finding_seconds,
            generating_seconds, finishing_seconds, static_cast<double>(output->code_size) / 1048576.0);
        fflush(stdout);
    }
} // namespace a2ae_live

int32_t a2ae_live::function_address(std::string_view name) {
    const auto found = function_addresses.find(std::string{ name });
    return found == function_addresses.end() ? 0 : found->second;
}

void a2ae_live::print_trace_at_fault() {
    print_end();
}

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx) {
    entrypoint(rdram, ctx);
}

gpr get_entrypoint_address() {
    return sm64::game_address(0x80246000);
}
