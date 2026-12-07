// The mods in the mods folder (lua_modlist.h).

#include "lua_modlist.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <set>
#include <system_error>
#include <tuple>
#include <utility>

#include "lua_draw.h"

namespace {
    using a2ae_lua::modlist::Mod;

    std::filesystem::path disabled_file() {
        return a2ae_lua::modlist::folder() / "disabled.txt";
    }

    std::string trimmed(std::string text) {
        text.erase(0, text.find_first_not_of(" \t"));
        text.erase(text.find_last_not_of(" \t\r") + 1);
        return text;
    }

    std::set<std::string> read_disabled() {
        std::set<std::string> ids;
        std::ifstream file{ disabled_file() };
        for (std::string line; std::getline(file, line);) {
            if (line = trimmed(line); !line.empty()) {
                ids.insert(line);
            }
        }
        return ids;
    }

    // What a mod's header says after `field`, the header being the comment lines its main file begins with.
    std::string header_field(const std::filesystem::path& main, const std::string& field) {
        std::ifstream file{ main };
        for (std::string line; std::getline(file, line) && line.starts_with("--");) {
            if (const size_t at = line.find(field); at != std::string::npos) {
                return trimmed(a2ae_lua::draw::unmarked(line.substr(at + field.size())));
            }
        }
        return {};
    }

    // The .lua files at a folder's top, by name: sm64coopdx runs those, main.lua in its place among them, and leaves
    // the ones in folders below to `require`.
    std::vector<std::filesystem::path> top_files(const std::filesystem::path& folder) {
        std::vector<std::filesystem::path> files;
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator{ folder, error }) {
            if (entry.is_regular_file(error) && entry.path().extension() == ".lua") {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());
        return files;
    }
} // namespace

std::filesystem::path a2ae_lua::modlist::folder() {
    if (const char* named = getenv("B3313_LUA_MODS")) {
        return named;
    }
    std::error_code error;
    return std::filesystem::current_path(error) / "lua-mods";
}

std::vector<Mod> a2ae_lua::modlist::find() {
    std::vector<Mod> mods;
    const std::set<std::string> disabled = read_disabled();
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator{ folder(), error }) {
        Mod mod;
        mod.path = entry.path();
        std::filesystem::path main = mod.path;
        if (entry.is_directory(error)) {
            main /= "main.lua";
            if (!std::filesystem::exists(main, error)) {
                continue;
            }
            mod.files = top_files(mod.path);
        } else if (mod.path.extension() == ".lua") {
            mod.files = { mod.path };
        } else {
            continue;
        }
        mod.id = mod.path.stem().string();
        mod.name = header_field(main, "name:");
        if (mod.name.empty()) {
            mod.name = mod.id;
        }
        mod.description = header_field(main, "description:");
        mod.enabled = !disabled.contains(mod.id);
        mods.push_back(std::move(mod));
    }
    std::sort(mods.begin(), mods.end(), [](const Mod& a, const Mod& b) { return std::tie(a.name, a.id) < std::tie(b.name, b.id); });
    return mods;
}

void a2ae_lua::modlist::set_enabled(const std::string& id, bool enabled) {
    std::set<std::string> disabled = read_disabled();
    if (enabled) {
        disabled.erase(id);
    } else {
        disabled.insert(id);
    }
    std::ofstream file{ disabled_file(), std::ios::trunc };
    for (const std::string& line : disabled) {
        file << line << '\n';
    }
}
