// The mods in the mods folder (lua_modlist.h).

#include "lua_modlist.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <set>
#include <string_view>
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

    std::string utf8(const std::filesystem::path& path) {
        const std::u8string text = path.u8string();
        return { text.begin(), text.end() };
    }

    // At most `most` bytes of `text`, as sm64coopdx's fields hold, cut where a character begins.
    std::string cut(std::string text, size_t most) {
        if (text.size() > most) {
            size_t end = most;
            while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
                end--;
            }
            text.resize(end);
        }
        return text;
    }

    // The header: the comment lines the main file begins with. A field is a line that begins with its name (`-- name:`),
    // the first of each name counting, as sm64coopdx reads them.
    void read_header(const std::filesystem::path& main, Mod& mod) {
        // sm64coopdx's sizes for the fields, less the end of its strings.
        constexpr size_t name_most = 63;
        constexpr size_t incompatible_most = 255;
        constexpr size_t category_most = 63;
        constexpr size_t description_most = 799;
        bool have_name = false;
        bool have_incompatible = false;
        bool have_category = false;
        bool have_description = false;
        std::ifstream file{ main, std::ios::binary };
        for (std::string line; std::getline(file, line) && line.starts_with("--");) {
            const auto field = [&line](std::string_view name) -> std::optional<std::string> {
                if (!line.starts_with(name)) {
                    return std::nullopt;
                }
                return trimmed(line.substr(name.size()));
            };
            if (auto value = field("-- name:"); value && !have_name) {
                mod.header_name = cut(std::move(*value), name_most);
                have_name = true;
            } else if (auto value = field("-- incompatible:"); value && !have_incompatible) {
                mod.incompatible = cut(std::move(*value), incompatible_most);
                have_incompatible = true;
            } else if (auto value = field("-- category:"); value && !have_category) {
                mod.category = cut(std::move(*value), category_most);
                have_category = true;
            } else if (auto value = field("-- description:"); value && !have_description) {
                mod.header_description = cut(std::move(*value), description_most);
                have_description = true;
            } else if (auto value = field("-- pausable:")) {
                mod.pausable = *value == "true";
            } else if (auto value = field("-- ignore-script-warnings:")) {
                mod.ignore_script_warnings = *value == "true";
            }
        }
    }

    // The .lua files at a folder's top, by name, byte by byte: sm64coopdx runs those, main.lua in its place among them,
    // and leaves the ones in folders below to `require`.
    std::vector<std::filesystem::path> top_files(const std::filesystem::path& folder) {
        std::vector<std::filesystem::path> files;
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator{ folder, error }) {
            if (entry.is_regular_file(error) && entry.path().extension() == ".lua") {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return utf8(a.filename()) < utf8(b.filename()); });
        return files;
    }

    // The files of a mod's folder that sm64coopdx counts as the mod's (mod_load_files in its src/pc/mods/mod.c).
    void count_files(Mod& mod) {
        struct Kind {
            const char* folder; // "" for the mod's own folder, searched at any depth
            std::vector<std::string> extensions;
        };
        static const Kind kinds[] = {
            { "", { ".lua", ".luac" } },     { "actors", { ".bin", ".col" } }, { "data", { ".bhv" } },
            { "textures", { ".tex" } },      { "levels", { ".lvl" } },
            { "sound", { ".m64", ".mp3", ".aiff", ".ogg" } },
        };
        std::error_code error;
        const auto take = [&](const std::filesystem::path& file, const Kind& kind) {
            const std::string extension = utf8(file.extension());
            if (std::find(kind.extensions.begin(), kind.extensions.end(), extension) == kind.extensions.end()) {
                return;
            }
            const std::u8string relative = file.lexically_relative(mod.path).generic_u8string();
            mod.all_files.emplace_back(relative.begin(), relative.end());
            mod.size += std::filesystem::file_size(file, error);
        };
        if (!mod.is_directory) {
            mod.all_files.push_back(mod.folder_name);
            mod.size = std::filesystem::file_size(mod.path, error);
            return;
        }
        for (const Kind& kind : kinds) {
            const std::filesystem::path folder = mod.path / kind.folder;
            if (kind.folder[0] == '\0') {
                for (auto it = std::filesystem::recursive_directory_iterator{ folder, error }; it != std::filesystem::recursive_directory_iterator{}; it.increment(error)) {
                    if (it->is_regular_file(error)) {
                        take(it->path(), kind);
                    }
                }
            } else {
                for (const auto& entry : std::filesystem::directory_iterator{ folder, error }) {
                    if (entry.is_regular_file(error)) {
                        take(entry.path(), kind);
                    }
                }
            }
        }
        std::sort(mod.all_files.begin(), mod.all_files.end());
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
        mod.folder_name = utf8(mod.path.filename());
        std::filesystem::path main = mod.path;
        if (entry.is_directory(error)) {
            main /= "main.lua";
            if (!std::filesystem::exists(main, error)) {
                continue;
            }
            mod.is_directory = true;
            mod.id = mod.folder_name;
            mod.files = top_files(mod.path);
        } else if (mod.path.extension() == ".lua") {
            mod.id = utf8(mod.path.stem());
            mod.files = { mod.path };
        } else {
            continue;
        }
        read_header(main, mod);
        if (mod.header_name.empty()) {
            mod.header_name = mod.folder_name;
        }
        mod.name = trimmed(a2ae_lua::draw::unmarked(mod.header_name));
        mod.description = trimmed(a2ae_lua::draw::unmarked(mod.header_description));
        if (mod.category.empty() && mod.name.starts_with("[CS]")) {
            mod.category = "cs"; // as sm64coopdx files character packs
        }
        count_files(mod);
        mod.enabled = !disabled.contains(mod.id);
        mods.push_back(std::move(mod));
    }
    std::sort(mods.begin(), mods.end(), [](const Mod& a, const Mod& b) { return std::tie(a.name, a.id) < std::tie(b.name, b.id); });
    return mods;
}

std::vector<std::string> a2ae_lua::modlist::tags(const Mod& mod) {
    std::vector<std::string> found;
    size_t at = 0;
    while ((at = mod.incompatible.find_first_not_of(" \t", at)) != std::string::npos) {
        const size_t end = mod.incompatible.find_first_of(" \t", at);
        found.push_back(mod.incompatible.substr(at, end - at));
        at = end;
    }
    return found;
}

std::string a2ae_lua::modlist::shared_tag(const Mod& a, const Mod& b) {
    const std::vector<std::string> theirs = tags(b);
    for (const std::string& tag : tags(a)) {
        if (std::find(theirs.begin(), theirs.end(), tag) != theirs.end()) {
            return tag;
        }
    }
    return {};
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
