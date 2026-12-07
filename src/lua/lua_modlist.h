// The mods in the mods folder: which there are, what each says of itself, and which the player has switched off.
//
// A mod is a `.lua` file, or a folder with a `main.lua`, as sm64coopdx has them. Its name and description are in the
// comment lines its main file begins with (`-- name:`, `-- description:`). sm64coopdx keeps which mods are on in its
// settings; here that is `disabled.txt` in the mods folder, a line for each mod switched off.

#ifndef B3313_LUA_MODLIST_H
#define B3313_LUA_MODLIST_H

#include <filesystem>
#include <string>
#include <vector>

namespace a2ae_lua::modlist {
    struct Mod {
        std::filesystem::path path; // its .lua file, or its folder
        std::string id;             // that file's or folder's name without ".lua": what its storage and its switch go by
        std::string name;           // its header's name without colour marks, or else its id
        std::string description;    // its header's description without colour marks, or nothing
        bool enabled = true;
        std::vector<std::filesystem::path> files; // the .lua files at its top, in the order sm64coopdx runs them
    };

    // The mods folder: `lua-mods` where the program runs, or what B3313_LUA_MODS names.
    std::filesystem::path folder();

    // Every mod there, on or off, in the order sm64coopdx loads them: by name.
    std::vector<Mod> find();

    // Switches a mod on or off for the next time the game starts.
    void set_enabled(const std::string& id, bool enabled);
} // namespace a2ae_lua::modlist

#endif
