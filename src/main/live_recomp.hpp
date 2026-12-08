#ifndef A2AE_LIVE_RECOMP_HPP
#define A2AE_LIVE_RECOMP_HPP

// The load-time build's recompiler (live_recomp.cpp, CMakeLists.txt's A2AE_LIVE).

#include <cstdint>
#include <string>

#include "recomp.h"

namespace a2ae_live {
    // Whether a failure to recompile is shown to the player in a box as well as printed: not when another program
    // started this one with --rom, which reads what it prints.
    void show_failures(bool shown);
    // What is wrong with the configuration at `path` (a version's <version>-mp.toml) and its syms file for the ROM
    // whose XXH3 is `rom_hash`, or nothing: each names the ROM it was made for, and one made for another ROM would
    // recompile the wrong code.
    std::string check_configuration(const char* path, uint64_t rom_hash);
    // Registers the runtime's section table, empty until on_init fills it.
    void register_sections();
    // Recompiles the game's code from the ROM the player chose, by the configuration at `config_path`, and fills the
    // section table: the work of the game entry's on_init_callback, which the runtime calls before the game starts.
    void on_init(const char* config_path, uint8_t* rdram, recomp_context* ctx);
    // With A2AE_LIVE_TRACE, prints the last functions each thread entered, as the program ending by itself does: for
    // a fault, whose code is generated and has no symbols.
    void print_trace_at_fault();
} // namespace a2ae_live

// Where the game's code starts, which main.cpp gives the runtime as the ahead-of-time build's generated code does.
gpr get_entrypoint_address();

#endif
