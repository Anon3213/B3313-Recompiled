// The load-time build (CMakeLists.txt's A2AE_LIVE, NOTES.md "Recompiling at load time"): the program carries none of
// the game's code. When the game starts, the code is recompiled from the player's ROM with N64Recomp's live recompiler
// (LiveRecomp, sljit), from the same function list and configuration N64Recomp is given ahead of time (a2ae-mp.toml
// and its syms file), and put where the ahead-of-time build's functions are: the runtime's section table, which
// load_overlays and every call by address go through.
//
// What the ahead-of-time recompiler takes from a2ae-mp.toml is taken here too: the renames of libultra's functions to
// the runtime's, the stubs, the ignored functions and the instruction patches. Its hooks are C text, which only the
// ahead-of-time build can compile: main_func's (the code segments, read out of its text), func_807F1C00's and
// display_and_vsync's (the frame times), and those that call src/game/hooks.cpp (wait_for_audio_frames's, the matrix
// groups around render_menus_and_dialogs and render_screen_transition, and Hi-res Font's at create_gfx_task_structure's
// return) are carried out here instead, a hook before a function's one return as a hook at its return; the others,
// checks for tests, are left out.

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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
#include <vector>

// The runtime's headers first: they include Windows.h, whose CONST rabbitizer's headers (through N64Recomp's) define
// as an attribute.
#include "librecomp/game.hpp"
#include "librecomp/overlays.hpp"
#include "librecomp/sections.h"

#include "recompiler/context.h"
#include "recompiler/generator.h"
#include "recompiler/live_recompiler.h"
// N64Recomp's configuration reader (src/config.cpp, built into this program).
#include "config.h"
#include "fmt/format.h"
#include <toml++/toml.hpp>

#include "live_recomp.hpp"

// When the frame began (main.cpp), for the frame-time hooks.
extern "C" long a2ae_frame_start;

// This project's work at the entry or return of game functions (src/game/hooks.cpp, a2ae.toml).
extern "C" void a2ae_wait_for_audio_frames(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_menus_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_menus_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_transition_begin(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_transition_end(uint8_t* rdram, recomp_context* ctx);
extern "C" void a2ae_frame_list_done(uint8_t* rdram, recomp_context* ctx);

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

    [[noreturn]] void fail(const std::string& message) {
        fprintf(stderr, "load-time recompiler: %s\n", message.c_str());
        fflush(stderr);
        std::exit(EXIT_FAILURE);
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
        void emit_branch_condition(const N64Recomp::ConditionalBranchOp&, const N64Recomp::InstructionContext&) const final {}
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
        LoadTimeGenerator(N64Recomp::LiveGenerator& live, const N64Recomp::Context& context, const std::vector<bool>& by_lookup)
            : live(live), context(context), by_lookup(by_lookup) {}
        mutable bool unexpected_static = false;

        // The game runs with the FPU's FR bit clear, where an odd float register is the upper half of the even one
        // below it (ctx->f_odd points into the even registers' upper halves). The live generator writes 64 bits for
        // lwc1 to an even register and for mov.s, where the C output writes 32: that overwrote the odd register, the
        // upper half of a double held in the pair (a double constant loaded upper word first, a callee restoring $f21
        // before $f20), and stopped Goddard's Mario head on "Non-singular matrix". mov.s is given as a 32-bit move;
        // lwc1 keeps the odd register in the odd register's own context slot, unused with FR clear, and puts it back.
        void process_binary_op(const N64Recomp::BinaryOp& op, const N64Recomp::InstructionContext& ctx) const final {
            if (op.type != N64Recomp::BinaryOpType::LW || op.output != N64Recomp::Operand::FtU32L || (ctx.ft & 1) != 0) {
                live.process_binary_op(op, ctx);
                return;
            }
            N64Recomp::InstructionContext pair = ctx;
            pair.fd = ctx.ft + 1;
            pair.fs = ctx.ft + 1;
            // The odd register (through f_odd) into its own slot, the load, then the odd register back, 32 bits.
            live.process_unary_op({ N64Recomp::UnaryOpType::None, N64Recomp::Operand::Fd, N64Recomp::Operand::FsU32L }, pair);
            live.process_binary_op(op, ctx);
            live.process_unary_op({ N64Recomp::UnaryOpType::None, N64Recomp::Operand::FdU32L, N64Recomp::Operand::Fs }, pair);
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
        void process_store_op(const N64Recomp::StoreOp& op, const N64Recomp::InstructionContext& ctx) const final { live.process_store_op(op, ctx); }
        void emit_function_start(const std::string& name, size_t index) const final {
            current = index;
            live.emit_function_start(name, index);
        }
        void emit_function_end() const final {
            live.emit_return(context, current);
            // Each jump table's holes (an entry of 0, analysis.cpp: data Troll Engine kept in a table, in cases the game
            // never takes) lead here, to stop the game as the C output's switch error does. The live generator has
            // no holes, so a hole is given a label of its own, at the switch's jr plus one, where no instruction is.
            for (uint32_t jr_vram : holes) {
                live.emit_label(fmt::format("L_{:08X}", jr_vram + 1));
                live.emit_do_break(jr_vram);
                live.emit_return(context, current);
            }
            holes.clear();
            live.emit_function_end();
        }
        void emit_function_call_lookup(uint32_t addr) const final { live.emit_function_call_lookup(addr); }
        void emit_function_call_by_register(int reg) const final { live.emit_function_call_by_register(reg); }
        void emit_function_call_reference_symbol(const N64Recomp::Context& c, uint16_t section, size_t symbol, uint32_t offset) const final {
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
            auto found = context.functions_by_name.find(name);
            if (found == context.functions_by_name.end() || by_lookup[found->second]) {
                fprintf(stderr, "load-time recompiler: a call of %s, a static function not found beforehand\n", name.c_str());
                unexpected_static = true;
                return;
            }
            live.emit_function_call(context, found->second);
        }
        void emit_tail_call_start(const N64Recomp::Context& c) const final { live.emit_tail_call_start(c); }
        void emit_goto(const std::string& target) const final { live.emit_goto(target); }
        void emit_label(const std::string& label) const final { live.emit_label(label); }
        void emit_jtbl_addend_declaration(const N64Recomp::JumpTable& jtbl, int reg) const final { live.emit_jtbl_addend_declaration(jtbl, reg); }
        void emit_branch_condition(const N64Recomp::ConditionalBranchOp& op, const N64Recomp::InstructionContext& ctx) const final { live.emit_branch_condition(op, ctx); }
        void emit_branch_close() const final { live.emit_branch_close(); }
        void emit_switch(const N64Recomp::Context& c, const N64Recomp::JumpTable& jtbl, int reg) const final {
            if (std::find(jtbl.entries.begin(), jtbl.entries.end(), 0u) == jtbl.entries.end()) {
                live.emit_switch(c, jtbl, reg);
                return;
            }
            N64Recomp::JumpTable filled = jtbl;
            std::replace(filled.entries.begin(), filled.entries.end(), 0u, jtbl.jr_vram + 1);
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
        N64Recomp::LiveGenerator& live;
        const N64Recomp::Context& context;
        const std::vector<bool>& by_lookup;
        mutable size_t current = 0;
        mutable std::vector<uint32_t> holes{};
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

    enum Hook : size_t {
        MainFunc, FrameStart, FrameEnd, AudioWait, MenusBegin, MenusEnd, TransitionBegin, TransitionEnd, FrameListDone, Traced
    };

    // The configuration's hooks that call src/game/hooks.cpp, by the function hooked and whether before its return.
    struct NativeHook {
        const char* func;
        bool at_return;
        Hook hook;
    };
    constexpr NativeHook native_hooks[] = {
        { "wait_for_audio_frames", false, AudioWait },
        { "render_menus_and_dialogs", false, MenusBegin },
        { "render_menus_and_dialogs", true, MenusEnd },
        { "render_screen_transition", false, TransitionBegin },
        { "render_screen_transition", true, TransitionEnd },
        { "create_gfx_task_structure", true, FrameListDone },
    };

    // A2AE_LIVE_TRACE: every function's entry, kept in a ring with its thread, and printed when the game's frame count
    // stops for three seconds, to find where a game that stopped is.
    struct Entry {
        std::atomic<uint32_t> thread;
        std::atomic<uint32_t> func;
    };
    constexpr size_t trace_size = 1 << 16;
    Entry trace[trace_size];
    std::atomic<size_t> trace_next{ 0 };
    std::vector<std::string> traced_names;

    void watch_frames(uint8_t* rdram) {
        int32_t last = -1;
        int still = 0;
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            int32_t now = MEM_W(0, (int32_t)0x8032D5D4);
            still = now == last ? still + 1 : 0;
            last = now;
            if (still == 3) {
                size_t end = trace_next.load();
                std::unordered_map<uint32_t, std::vector<uint32_t>> by_thread{};
                for (size_t i = end > trace_size ? end - trace_size : 0; i < end; i++) {
                    const Entry& e = trace[i % trace_size];
                    std::vector<uint32_t>& calls = by_thread[e.thread.load()];
                    if (calls.empty() || calls.back() != e.func.load()) {
                        calls.push_back(e.func.load());
                    }
                }
                printf("load-time recompiler: the game stopped at frame %d; the last functions entered:\n", now);
                for (auto& [thread, calls] : by_thread) {
                    printf("thread %u:", thread);
                    for (size_t i = calls.size() > 150 ? calls.size() - 150 : 0; i < calls.size(); i++) {
                        printf(" %s", traced_names[calls[i]].c_str());
                    }
                    printf("\n");
                }
                fflush(stdout);
            }
        }
    }

    // As the configuration's hooks on main_func, func_807F1C00 and display_and_vsync (a2ae.toml), whose words these
    // are, and its hooks that call src/game/hooks.cpp.
    void run_hook(uint8_t* rdram, recomp_context* ctx, size_t hook) {
        if (hook >= Traced) {
            size_t at = trace_next.fetch_add(1);
            trace[at % trace_size].thread.store(GetCurrentThreadId());
            trace[at % trace_size].func.store(static_cast<uint32_t>(hook - Traced));
            return;
        }
        switch (hook) {
            case AudioWait:
                a2ae_wait_for_audio_frames(rdram, ctx);
                break;
            case MenusBegin:
                a2ae_menus_begin(rdram, ctx);
                break;
            case MenusEnd:
                a2ae_menus_end(rdram, ctx);
                break;
            case TransitionBegin:
                a2ae_transition_begin(rdram, ctx);
                break;
            case TransitionEnd:
                a2ae_transition_end(rdram, ctx);
                break;
            case FrameListDone:
                a2ae_frame_list_done(rdram, ctx);
                break;
            case MainFunc:
                for (const Segment& segment : boot_segments) {
                    load_overlays(segment.rom, segment.ram, segment.size);
                }
                break;
            case FrameStart: {
                a2ae_frame_start = clock();
                static int started, frames;
                if (!started) {
                    const char* level = getenv("A2AE_START_LEVEL");
                    if (level == NULL) {
                        started = 1;
                    } else if (MEM_H(0, (int32_t)0x8032DDF8) > 1 && ++frames > 60) {
                        MEM_B(0, (int32_t)0x8033B248) = 0;
                        MEM_H(0, (int32_t)0x8033B250) = atoi(level);
                        MEM_H(0, (int32_t)0x8033B238) = 4;
                        started = 1;
                    }
                }
                break;
            }
            case FrameEnd: {
                static long first, last, prev;
                static int frames, late;
                static long longest;
                frames++;
                long now = clock();
                if (first == 0) first = now;
                if (prev != 0) {
                    long took = now - prev;
                    if (took > longest) longest = took;
                    if (took > 45) {
                        late++;
                        printf("slow frame at %.2f s: %ld ms, the game's work %ld ms, level %d area %d\n", (now - first) / 1000.0,
                            took, now - a2ae_frame_start, MEM_H(0, (int32_t)0x8032DDF8), MEM_H(0, (int32_t)0x8033BACA));
                    }
                }
                prev = now;
                if (now - last >= 5000) {
                    printf("game frames per second: %.1f, longest %ld ms, %d over 45 ms\n", frames * 1000.0 / (now - last),
                        longest, late);
                    fflush(NULL);
                    last = now;
                    frames = 0;
                    late = 0;
                    longest = 0;
                }
                break;
            }
        }
    }

    // As N64Recomp's main.cpp prepares a context read from a symbols file for its configuration.
    void prepare(N64Recomp::Context& context, const N64Recomp::Config& config) {
        auto rename = [&context](size_t index, const std::string& name) {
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
        auto named = [&context](const std::string& name, const char* what) -> N64Recomp::Function& {
            auto found = context.functions_by_name.find(name);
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
            size_t index = (static_cast<uint32_t>(patch.vram) - func.vram) / sizeof(uint32_t);
            if (index >= func.words.size()) {
                fail("an instruction patch lies outside " + func.name);
            }
            func.words[index] = byteswap(patch.value);
        }
    }

    // As N64Recomp's main.cpp makes a function of each static it found, and finds the statics those call in turn.
    size_t add_statics(N64Recomp::Context& context) {
        FindingGenerator finder{};
        std::vector<std::vector<uint32_t>> statics(context.sections.size());
        std::ostringstream unused{};
        size_t original_count = context.functions.size();
        for (size_t index = 0; index < original_count; index++) {
            const N64Recomp::Function& func = context.functions[index];
            if (!func.ignored && !func.words.empty()) {
                if (!N64Recomp::recompile_function_custom(finder, context, index, unused, statics, false)) {
                    fail("could not read " + func.name);
                }
            }
        }
        for (size_t section_index = 0; section_index < context.sections.size(); section_index++) {
            N64Recomp::Section& section = context.sections[section_index];
            std::vector<uint32_t> section_starts = section.function_addrs;
            std::sort(section_starts.begin(), section_starts.end());
            std::set<uint32_t> known{ statics[section_index].begin(), statics[section_index].end() };
            std::vector<uint32_t> pending{ known.begin(), known.end() };
            for (size_t next = 0; next < pending.size(); next++) {
                uint32_t vram = pending[next];
                uint32_t end = section.ram_addr + section.size;
                // The first function at or after it, as main.cpp: a static where a function of no size starts is empty.
                auto after = std::lower_bound(section_starts.begin(), section_starts.end(), vram);
                if (after != section_starts.end()) {
                    end = *after;
                }
                for (uint32_t other : known) {
                    if (other > vram && other < end) {
                        end = other;
                    }
                }
                uint32_t rom = vram - section.ram_addr + section.rom_addr;
                const uint32_t* words = reinterpret_cast<const uint32_t*>(context.rom.data() + rom);
                size_t index = context.functions.size();
                char name_text[32];
                snprintf(name_text, sizeof(name_text), "static_%zu_%08X", section_index, vram);
                std::string name{ name_text };
                context.functions.emplace_back(vram, rom, std::vector<uint32_t>(words, words + (end - vram) / 4), name,
                    static_cast<uint16_t>(section_index), false);
                context.functions_by_vram[vram].push_back(index);
                context.functions_by_name[name] = index;
                context.section_functions[section_index].push_back(index);
                size_t before = statics[section_index].size();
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

    // The configuration: a2ae-mp.toml in the working directory, or the file A2AE_LIVE_CONFIG names.
    std::string configuration_path() {
        const char* named = getenv("A2AE_LIVE_CONFIG");
        return named != nullptr ? named : "a2ae-mp.toml";
    }

    // The XXH3 of the ROM a file says it was made for: its [rom] table's xxh3, 16 hex digits (tools/find_funcs.py
    // writes it into the syms file, tools/recomp_a2ae.sh mp copies it into a2ae-mp.toml). Nothing if it says none or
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
}

namespace a2ae_live {
    std::string check_configuration(uint64_t rom_hash) {
        std::string path = configuration_path();
        N64Recomp::Config config{ path.c_str() };
        if (!config.good()) {
            return "cannot read the configuration " + path + ", which it reads from the folder holding its assets";
        }
        for (std::filesystem::path file : { std::filesystem::path{ path }, config.symbols_file_path }) {
            std::optional<uint64_t> hash = made_for(file);
            file.make_preferred();
            if (!hash.has_value()) {
                return file.string() + " does not say which ROM it was made for: it is not this program's file, or older "
                    "than it";
            }
            if (*hash != rom_hash) {
                return fmt::format("{} was made for another ROM (XXH3 {:016x}) than this program (XXH3 {:016x}): the "
                    "program and its .toml files must come from the same build", file.string(), *hash, rom_hash);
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

    void on_init(uint8_t* rdram, recomp_context*) {
        using clock = std::chrono::steady_clock;
        auto start = clock::now();
        auto seconds = [](clock::time_point from) { return std::chrono::duration<double>(clock::now() - from).count(); };

        // check_configuration, at the program's start, made sure that it is the ROM's.
        std::string config_path = configuration_path();
        N64Recomp::Config config{ config_path.c_str() };
        if (!config.good()) {
            fail("cannot read the configuration " + config_path);
        }
        std::span<const uint8_t> rom = recomp::get_rom();
        N64Recomp::Context context{};
        if (!N64Recomp::Context::from_symbol_file(config.symbols_file_path, std::vector<uint8_t>(rom.begin(), rom.end()),
                context, true)) {
            fail("cannot read the functions in " + config.symbols_file_path.string());
        }
        N64Recomp::live_recompiler_init();
        prepare(context, config);

        // The hooks the configuration has as C text.
        std::unordered_map<size_t, size_t> entry_hooks{};
        std::unordered_map<size_t, size_t> return_hooks{};
        for (const N64Recomp::FunctionTextHook& hook : config.function_hooks) {
            size_t index = context.functions_by_name.at(hook.func_name);
            const NativeHook* native = nullptr;
            for (const NativeHook& known : native_hooks) {
                if (hook.func_name == known.func && (hook.before_vram != 0) == known.at_return) {
                    native = &known;
                }
            }
            if (native != nullptr && native->at_return) {
                // Run at each return here: so the hook must be before the function's one jr $ra, as it is ahead of
                // time, where it runs before that instruction alone.
                const N64Recomp::Function& func = context.functions[index];
                size_t returns = 0;
                bool at_jr_ra = false;
                for (size_t i = 0; i < func.words.size(); i++) {
                    if (byteswap(func.words[i]) == 0x03E00008u) {
                        returns++;
                        at_jr_ra |= func.vram + i * 4 == static_cast<uint32_t>(hook.before_vram);
                    }
                }
                if (returns != 1 || !at_jr_ra) {
                    fail("the hook on " + hook.func_name + " is not before its one return");
                }
                return_hooks[index] = native->hook;
            } else if (native != nullptr) {
                entry_hooks[index] = native->hook;
            } else if (hook.func_name == "main_func" && hook.before_vram == 0) {
                static const std::regex call{ R"(load_overlays\((0x[0-9A-Fa-f]+), \(int\)(0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+)\))" };
                for (std::sregex_iterator it{ hook.text.begin(), hook.text.end(), call }, end; it != end; ++it) {
                    boot_segments.push_back({ static_cast<uint32_t>(std::stoul((*it)[1], nullptr, 16)),
                        static_cast<int32_t>(std::stoul((*it)[2], nullptr, 16)), static_cast<uint32_t>(std::stoul((*it)[3], nullptr, 16)) });
                }
                entry_hooks[index] = MainFunc;
            } else if (hook.func_name == "func_807F1C00" && hook.before_vram == 0) {
                entry_hooks[index] = FrameStart;
            } else if (hook.func_name == "display_and_vsync" && hook.before_vram == 0) {
                entry_hooks[index] = FrameEnd;
            } else {
                printf("load-time recompiler: leaves out the hook on %s\n", hook.func_name.c_str());
            }
        }
        if (boot_segments.empty()) {
            fail("main_func's hook loads no code segments");
        }

        auto finding = clock::now();
        size_t statics = add_statics(context);
        double finding_seconds = seconds(finding);

        if (getenv("A2AE_LIVE_TRACE") != nullptr) {
            for (size_t index = 0; index < context.functions.size(); index++) {
                traced_names.push_back(context.functions[index].name);
                entry_hooks.emplace(index, Traced + index);
            }
            std::thread{ watch_frames, rdram }.detach();
        }

        // Which functions are called by address: those the runtime supplies.
        // A static is made even when empty, as ahead of time, where it returns at once.
        std::vector<bool> by_lookup(context.functions.size());
        size_t first_static = context.functions.size() - statics;
        for (size_t index = 0; index < context.functions.size(); index++) {
            const N64Recomp::Function& func = context.functions[index];
            by_lookup[index] = func.ignored || (func.words.empty() && index < first_static);
        }

        auto generating = clock::now();
        N64Recomp::LiveGeneratorInputs inputs{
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
            .entry_func_hooks = std::move(entry_hooks),
            .return_func_hooks = std::move(return_hooks),
            .original_section_indices = {},
        };
        std::vector<std::vector<uint32_t>> no_statics(context.sections.size());
        if (getenv("A2AE_LIVE_DIAGNOSE") != nullptr) {
            // Each function alone, with every call by address, to name those sljit cannot generate.
            std::vector<bool> all_by_lookup(context.functions.size(), true);
            size_t bad = 0;
            for (size_t index = 0; index < context.functions.size(); index++) {
                if (by_lookup[index]) {
                    continue;
                }
                N64Recomp::LiveGenerator one{ context.functions.size(), inputs };
                LoadTimeGenerator alone{ one, context, all_by_lookup };
                std::ostringstream unused{};
                bool read = N64Recomp::recompile_function_custom(alone, context, index, unused, no_statics, false);
                N64Recomp::LiveGeneratorOutput made = one.finish();
                if (!read || !made.good) {
                    printf("load-time recompiler: cannot generate %s (0x%08X, %zu words)\n", context.functions[index].name.c_str(),
                        context.functions[index].vram, context.functions[index].words.size());
                    bad++;
                }
            }
            printf("load-time recompiler: %zu functions cannot be generated\n", bad);
            fflush(stdout);
        }
        N64Recomp::LiveGenerator live{ context.functions.size(), inputs };
        LoadTimeGenerator generator{ live, context, by_lookup };
        size_t generated = 0;
        for (size_t index = 0; index < context.functions.size(); index++) {
            if (by_lookup[index]) {
                continue;
            }
            std::ostringstream unused{};
            if (!N64Recomp::recompile_function_custom(generator, context, index, unused, no_statics, false) ||
                generator.unexpected_static) {
                fail("could not recompile " + context.functions[index].name);
            }
            generated++;
        }
        double generating_seconds = seconds(generating);
        auto finishing = clock::now();
        output = std::make_unique<N64Recomp::LiveGeneratorOutput>(live.finish());
        if (!output->good) {
            fail("sljit could not generate the code");
        }
        double finishing_seconds = seconds(finishing);

        // The section table, as N64Recomp writes it ahead of time (recomp_overlays.inl), pointing at the code made now.
        section_funcs.assign(context.sections.size(), {});
        section_table.clear();
        for (size_t section_index = 0; section_index < context.sections.size(); section_index++) {
            const N64Recomp::Section& section = context.sections[section_index];
            for (size_t index : context.section_functions[section_index]) {
                const N64Recomp::Function& func = context.functions[index];
                recomp_func_t* pointer = nullptr;
                if (func.ignored) {
                    // The runtime's, if it has one (the ahead-of-time build calls an ignored function by its name).
                    pointer = native_named(func.name);
                } else if (!by_lookup[index]) {
                    pointer = output->functions[index];
                }
                if (pointer == nullptr) {
                    continue;  // ignored: the ahead-of-time table leaves it out too
                }
                section_funcs[section_index].push_back(
                    { pointer, func.vram - section.ram_addr, static_cast<uint32_t>(func.reimplemented ? 0 : func.words.size() * 4) });
                if (func.rom == 0x1000 && func.vram == static_cast<uint32_t>(config.entrypoint)) {
                    entrypoint = pointer;
                }
            }
            section_table.push_back({ section.rom_addr, section.ram_addr, section.size, section_funcs[section_index].data(),
                section_funcs[section_index].size(), nullptr, 0, section_index });
        }
        if (entrypoint == nullptr) {
            fail("no function at the entrypoint");
        }
        recomp::overlays::register_overlays(
            { .code_sections = section_table.data(), .num_code_sections = section_table.size(), .total_num_sections = section_table.size() },
            { .table = overlays_by_index, .len = 1 });
        // As the runtime's init did before this was here to fill the table.
        recomp::overlays::init_overlays();
        load_overlays(0x1000, config.entrypoint, 1024 * 1024);

        printf("load-time recompiler: %zu functions (%zu statics) recompiled in %.2f s: reading %.2f s, statics %.2f s, "
               "generating %.2f s, sljit %.2f s, %.1f MB of code\n",
            generated, statics, seconds(start), seconds(start) - finding_seconds - generating_seconds - finishing_seconds,
            finding_seconds, generating_seconds, finishing_seconds, output->code_size / 1048576.0);
        fflush(stdout);
    }
}

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx) {
    entrypoint(rdram, ctx);
}

gpr get_entrypoint_address() {
    return (gpr)(int32_t)0x80246000u;
}
