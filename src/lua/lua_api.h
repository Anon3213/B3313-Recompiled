// Lua mods: scripts written for sm64coopdx's Lua API, run beside the recompiled game.
//
// sm64coopdx is a PC port: its mods read C structs in the port's own memory and call its C functions. Here the game is
// the console's, in the console's memory, so the same names are mapped onto that: a struct is an address in RDRAM with
// a table of its fields' offsets (generated from the decompilation's headers by tools/gen_lua_api.py), a function is
// the recompiled game function of that name, called with its arguments in the registers the console's calling
// convention puts them in, and a hook is this program's own code at the entry or return of a game function
// (src/main/live_recomp.cpp), which calls into Lua. docs/LUA.md says what of the API is here and what is not.

#ifndef B3313_LUA_API_H
#define B3313_LUA_API_H

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "recomp.h"

namespace a2ae_lua {
    // What a field, an argument or a return value is, as the generated tables say it.
    enum class Kind : uint8_t {
        Void,
        U8,
        S8,
        U16,
        S16,
        U32,
        S32,
        U64,
        S64,
        F32,
        F64,
        Bool,
        Struct,  // a struct held by value (type: its index in types)
        Pointer, // a pointer to a described struct (type: its index in types)
        Opaque,  // any other pointer, or a function's: an address
        String,  // a C string's address
    };

    struct FieldInfo {
        const char* name;
        uint16_t offset;
        Kind kind;
        uint16_t type;
        uint16_t count; // over 1: an array of that element
    };

    struct TypeInfo {
        const char* name;
        uint16_t size;
        const FieldInfo* fields;
        uint16_t field_count;
    };

    struct ArgInfo {
        Kind kind;
        uint16_t type;
    };

    struct FunctionInfo {
        const char* name;
        ArgInfo ret;
        uint8_t arg_count;
        ArgInfo args[8];
    };

    struct IntConstant {
        const char* name;
        int64_t value;
    };

    struct FloatConstant {
        const char* name;
        double value;
    };

    // sm64coopdx's own names (tools/gen_lua_compat.py): a function of its API and the kind of value it returns, its
    // number for a behavior with the behavior script's segmented address in the game, and its number for a model
    // with the game's.
    struct CompatFunction {
        const char* name;
        char returns;
    };

    struct CompatBehavior {
        const char* name;
        int id;
        uint32_t address;
    };

    struct CompatModel {
        const char* name;
        int id;
        int game;
    };

    // A game function this program hooks for Lua, at its entry or at its returns.
    struct GameHook {
        const char* func;
        bool at_return;
    };

    // The hooks to put in the game, in the order of their numbers: live_recomp.cpp gives each present function's hook
    // the number that is its index here, and calls run_game_hook with it.
    std::span<const GameHook> game_hooks();

    // A hooked function was entered or is returning, on the game's thread, its registers in ctx.
    void run_game_hook(uint8_t* rdram, recomp_context* ctx, size_t hook);

    // The byte a hook at a function's entry sets to have the function skipped (the live generator returns from
    // the function when it is set as the hook comes back), and its clearing, for the hooks that are not Lua's.
    const uint8_t* skip_function();
    void clear_skip();
    // From a hook at a function's entry, the program's own too: the function returns at once when the hook does.
    void skip_hooked_function();

    // Once a frame, from the game's thread, before the game's own work.
    void run_frame(uint8_t* rdram, recomp_context* ctx);

    // This program's version, as mods are told it in B3313_RECOMPILED_VERSION; given once, before the game starts.
    void set_program_version(std::string_view version);

    // From the program's crash handler, at a fault that will end it: if a mod's function was running on the thread
    // that faulted, says which in the mods folder, so that the next start runs no mod and names it. Once at most.
    void note_crash();
} // namespace a2ae_lua

namespace a2ae_live {
    // The address of the game function the syms file gives that name, or 0.
    int32_t function_address(std::string_view name);
} // namespace a2ae_live

#endif
