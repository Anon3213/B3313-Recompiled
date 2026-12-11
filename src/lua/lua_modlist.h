// The mods in the mods folder: which there are, what each says of itself, and which the player has switched off.
//
// A mod is a `.lua` file, or a folder with a `main.lua`, as sm64coopdx has them. What it says of itself is in the
// comment lines its main file begins with, read as sm64coopdx reads them (`-- name:`, `-- description:`,
// `-- incompatible:`, `-- category:`, `-- pausable:`, `-- ignore-script-warnings:`). sm64coopdx keeps which mods are
// on in its settings; here that is `disabled.txt` in the mods folder, a line for each mod switched off.
//
// A session's server may offer its mods to the players who lack them. Those the player took, the bridge that joined
// the session names to the game (B3313_SESSION_MODS, the folder of its cache, and B3313_SESSION_MOD_LIST,
// "<sha256>:<id>|…"): each is a bundle file, `<sha256>.mod`, of its Lua files, which is read whole, checked against
// its hash, and run from memory, never unpacked. Such a mod runs in place of the player's own of the same id.

#ifndef B3313_LUA_MODLIST_H
#define B3313_LUA_MODLIST_H

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace a2ae_lua::modlist {
    struct Mod {
        std::filesystem::path path; // its .lua file, or its folder; for a server's mod, its bundle
        std::string id;             // that file's or folder's name, without ".lua": what its storage and switch go by
        std::string folder_name;    // that file's or folder's name, as sm64coopdx's `relativePath` has it
        // As its header writes them, colour marks and all (sm64coopdx's `name` and `description`); the name is the
        // file's or folder's name where the header gives none, as there.
        std::string header_name;
        std::string header_description;
        std::string name;         // the header's name without colour marks: what the list shows, and the mods load by
        std::string description;  // the description without colour marks, or nothing
        std::string incompatible; // its tags, apart by spaces: two mods that share one do not both run
        std::string category;
        bool pausable = true;
        bool ignore_script_warnings = false;
        bool is_directory = false;
        bool enabled = true;
        // The .lua files at its top, in the order sm64coopdx runs them, by their paths in the mod (for a mod of one
        // file, that file's name).
        std::vector<std::string> files;
        // Every file of it that sm64coopdx counts, as paths in the mod with `/` between folders: its Lua files at any
        // depth, and in `actors`, `data`, `textures`, `levels` and `sound` the kinds of file each holds there.
        std::vector<std::string> all_files;
        uint64_t size = 0; // the bytes of those files
        // A mod of the session's server: its files, by their paths in the mod, as its bundle holds them. Nothing for
        // a mod of the mods folder, whose files are read from the disk.
        std::shared_ptr<const std::map<std::string, std::string>> bundle;
    };

    // Whether a mod is one the session's server offered, which the player took.
    inline bool from_server(const Mod& mod) {
        return mod.bundle != nullptr;
    }

    // A file of a mod, by its path in the mod ("main.lua", "lib/util.lua"; for a mod of one file, that file's name):
    // its bytes, or nothing if the mod has no such file or it could not be read.
    std::optional<std::string> read(const Mod& mod, const std::string& name);

    // Whether a mod has a file at that path in it.
    bool has(const Mod& mod, const std::string& name);

    // The mods folder: `lua-mods` where the program runs, or what B3313_LUA_MODS names.
    std::filesystem::path folder();

    // Every mod there, on or off, and the session's server's that the player took, each in place of the player's own
    // of its id; in the order sm64coopdx loads them: by name without colour marks, byte by byte.
    std::vector<Mod> find();

    // Why each of the server's mods that the bridge named and that does not run was refused, in the player's words.
    const std::vector<std::string>& session_troubles();

    // The tags of a mod's `incompatible` field.
    std::vector<std::string> tags(const Mod& mod);

    // A tag the two mods share, or nothing.
    std::string shared_tag(const Mod& a, const Mod& b);

    // Switches a mod on or off for the next time the game starts.
    void set_enabled(const std::string& id, bool enabled);
} // namespace a2ae_lua::modlist

#endif
