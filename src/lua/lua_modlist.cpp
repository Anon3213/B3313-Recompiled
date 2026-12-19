// The mods in the mods folder (lua_modlist.h).

#include "lua_modlist.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#include "lua_draw.h"
#include "lua_net.h"
#include "sha256.h"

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
    void read_header(std::istream& file, Mod& mod) {
        // sm64coopdx's sizes for the fields, less the end of its strings: the name's and the description's as B3313
        // Extended Multiplayer's server takes them (b3313_link.h).
        using b3313_link::description_most;
        using b3313_link::name_most;
        constexpr size_t incompatible_most = 255;
        constexpr size_t category_most = 63;
        bool have_name = false;
        bool have_incompatible = false;
        bool have_category = false;
        bool have_description = false;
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

    // The entries at `folder`'s top, or those read before an error, or none if it cannot be read. Not a range-for over
    // a directory_iterator: its ++ throws if reading the folder fails part of the way.
    std::vector<std::filesystem::directory_entry> entries_of(const std::filesystem::path& folder) {
        std::vector<std::filesystem::directory_entry> entries;
        std::error_code error;
        for (auto it = std::filesystem::directory_iterator{ folder, error }; !error && it != std::filesystem::directory_iterator{};
             it.increment(error)) {
            entries.push_back(*it);
        }
        return entries;
    }

    // The .lua files at a folder's top, by name, byte by byte: sm64coopdx runs those, main.lua in its place among them,
    // and leaves the ones in folders below to `require`.
    std::vector<std::string> top_files(const std::filesystem::path& folder) {
        std::vector<std::string> files;
        std::error_code error;
        for (const auto& entry : entries_of(folder)) {
            if (entry.is_regular_file(error) && entry.path().extension() == ".lua") {
                files.push_back(utf8(entry.path().filename()));
            }
        }
        std::sort(files.begin(), files.end());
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
        // A file that cannot be measured (gone since it was listed) adds nothing: file_size gives -1 then.
        const auto size_of = [&](const std::filesystem::path& file) -> std::uintmax_t {
            const std::uintmax_t size = std::filesystem::file_size(file, error);
            return error ? 0 : size;
        };
        const auto take = [&](const std::filesystem::path& file, const Kind& kind) {
            const std::string extension = utf8(file.extension());
            if (std::find(kind.extensions.begin(), kind.extensions.end(), extension) == kind.extensions.end()) {
                return;
            }
            const std::u8string relative = file.lexically_relative(mod.path).generic_u8string();
            mod.all_files.emplace_back(relative.begin(), relative.end());
            mod.size += size_of(file);
        };
        if (!mod.is_directory) {
            mod.all_files.push_back(mod.folder_name);
            mod.size = size_of(mod.path);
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
                for (const auto& entry : entries_of(folder)) {
                    if (entry.is_regular_file(error)) {
                        take(entry.path(), kind);
                    }
                }
            }
        }
        std::sort(mod.all_files.begin(), mod.all_files.end());
    }

    // What a mod says of itself, from its main file, with the names and category that follow from it.
    void describe(Mod& mod, std::istream& main) {
        read_header(main, mod);
        if (mod.header_name.empty()) {
            mod.header_name = mod.folder_name;
        }
        mod.name = trimmed(a2ae_lua::draw::unmarked(mod.header_name));
        mod.description = trimmed(a2ae_lua::draw::unmarked(mod.header_description));
        if (mod.category.empty() && mod.name.starts_with("[CS]")) {
            mod.category = "cs"; // as sm64coopdx files character packs
        }
    }

    // --- The session's mods ---

    // The most a server offers: a bundle's bytes, and its mods.
    using b3313_link::bundle_most;
    using b3313_link::offers_most;

    struct Session {
        std::vector<Mod> mods;
        std::vector<std::string> troubles;
    };

    // An environment variable, read as the system holds it (on Windows, in UTF-16, so a folder under any user name
    // is read whole), or nothing if it is not set or is empty.
    std::optional<std::filesystem::path> environment(const char* name) {
#ifdef _WIN32
        const std::wstring wide{ name, name + std::strlen(name) }; // the names are ASCII
        const wchar_t* text = _wgetenv(wide.c_str());
#else
        const char* text = std::getenv(name);
#endif
        if (text == nullptr || text[0] == 0) {
            return std::nullopt;
        }
        return std::filesystem::path{ text };
    }

    // The 32 bytes a hash's 64 lower-case hex digits write, as the bridge writes them, or nothing.
    std::optional<std::array<uint8_t, 32>> from_hex(std::string_view text) {
        if (text.size() != 64) {
            return std::nullopt;
        }
        std::array<uint8_t, 32> bytes{};
        for (size_t i = 0; i < text.size(); i++) {
            const char digit = text[i];
            int value = 0;
            if (digit >= '0' && digit <= '9') {
                value = digit - '0';
            } else if (digit >= 'a' && digit <= 'f') {
                value = digit - 'a' + 10;
            } else {
                return std::nullopt;
            }
            bytes[i / 2] = static_cast<uint8_t>((bytes[i / 2] << 4) | value);
        }
        return bytes;
    }

    // Whether an id may be a server's mod's: as the protocol's is_fit_id, one to sixty-four bytes, none of them a
    // control character or one Windows keeps out of a file's name, not beginning or ending with a space or a dot, and
    // not a name Windows gives a device. Its saved values are kept in a file of that name.
    bool is_fit_id(std::string_view id) {
        if (id.empty() || id.size() > 64) {
            return false;
        }
        const auto ends_fit = [](char end) { return end != ' ' && end != '.'; };
        if (!ends_fit(id.front()) || !ends_fit(id.back())) {
            return false;
        }
        for (size_t i = 0; i < id.size(); i++) {
            const auto byte = static_cast<unsigned char>(id[i]);
            // U+0080 to U+009F, the other control characters, are 0xC2 0x80 to 0xC2 0x9F in UTF-8.
            const bool c1 = byte == 0xC2 && i + 1 < id.size() && static_cast<unsigned char>(id[i + 1]) <= 0x9F &&
                            static_cast<unsigned char>(id[i + 1]) >= 0x80;
            if (byte < 0x20 || byte == 0x7F || c1 || std::string_view{ "/\\:*?\"<>|" }.find(id[i]) != std::string_view::npos) {
                return false;
            }
        }
        // A device's name is one even with an extension after it, as `nul.txt`.
        std::string stem{ id.substr(0, id.find('.')) };
        std::transform(stem.begin(), stem.end(), stem.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") {
            return false;
        }
        const bool numbered = stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '0' && stem[3] <= '9';
        return !numbered;
    }

    // Whether a path in a bundle may be one: a Lua file's, its folders apart by `/`, none of them empty, `.` or `..`,
    // and no character that could make it another place (`\`, `:`) or a control character. A bundle's files are
    // only ever read from memory, but `require` finds them by such paths.
    bool is_fit_path(std::string_view path) {
        if (!path.ends_with(".lua") || path.starts_with('/')) {
            return false;
        }
        for (const char c : path) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20 || byte == 0x7F || c == '\\' || c == ':') {
                return false;
            }
        }
        size_t at = 0;
        while (at <= path.size()) {
            const size_t end = std::min(path.find('/', at), path.size());
            const std::string_view part = path.substr(at, end - at);
            if (part.empty() || part == "." || part == "..") {
                return false;
            }
            at = end + 1;
        }
        return true;
    }

    // A bundle's files: each its path, a zero, its length in eight bytes high first, and its bytes, in the order of
    // their paths byte by byte, as the server makes it. Nothing, with why, for a bundle not so made.
    std::optional<std::map<std::string, std::string>> unbundle(const std::string& bytes, std::string& why) {
        std::map<std::string, std::string> files;
        size_t at = 0;
        while (at < bytes.size()) {
            const size_t end = bytes.find('\0', at);
            if (end == std::string::npos || bytes.size() - end - 1 < 8) {
                why = "it is cut short";
                return std::nullopt;
            }
            std::string name = bytes.substr(at, end - at);
            uint64_t length = 0;
            for (size_t i = 0; i < 8; i++) {
                length = (length << 8) | static_cast<unsigned char>(bytes[end + 1 + i]);
            }
            at = end + 9;
            if (length > bytes.size() - at) {
                why = "it is cut short";
                return std::nullopt;
            }
            if (!is_fit_path(name)) {
                why = "it holds a file that is not Lua, or not named as a mod's file is";
                return std::nullopt;
            }
            if (!files.empty() && !(files.rbegin()->first < name)) {
                why = "its files are not in order";
                return std::nullopt;
            }
            files.emplace_hint(files.end(), std::move(name), bytes.substr(at, static_cast<size_t>(length)));
            at += static_cast<size_t>(length);
        }
        return files;
    }

    // A server's mod from its bundle in the cache, or nothing, with why.
    std::optional<Mod> session_mod(const std::filesystem::path& folder, std::string_view hex, const std::array<uint8_t, 32>& hash,
                                   const std::string& id, std::string& why) {
        Mod mod;
        mod.path = folder / std::string{ std::string{ hex } + ".mod" };
        std::error_code error;
        const uintmax_t size = std::filesystem::file_size(mod.path, error);
        if (error) {
            why = "it is not in the folder the bridge named";
            return std::nullopt;
        }
        if (size > bundle_most) {
            why = "it is larger than a server may offer";
            return std::nullopt;
        }
        // At most one byte more than a bundle may hold, should the file have grown since it was measured.
        std::ifstream in{ mod.path, std::ios::binary };
        std::string bytes(static_cast<size_t>(bundle_most) + 1, '\0');
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        bytes.resize(static_cast<size_t>(in.gcount()));
        if (bytes.size() > bundle_most) {
            why = "it is larger than a server may offer";
            return std::nullopt;
        }
        a2ae_lua::Sha256 check;
        check.add(bytes);
        if (in.bad() || check.finish() != hash) {
            why = "its file is not the mod the bridge named";
            return std::nullopt;
        }
        auto files = unbundle(bytes, why);
        if (!files) {
            return std::nullopt;
        }
        // A folder mod has a main.lua; a mod of one file is that file alone, named for the mod.
        mod.id = id;
        if (files->contains("main.lua")) {
            mod.is_directory = true;
            mod.folder_name = id;
            for (const auto& [name, _] : *files) {
                if (name.find('/') == std::string::npos) {
                    mod.files.push_back(name);
                }
            }
        } else if (files->size() == 1 && files->begin()->first == id + ".lua") {
            mod.folder_name = id + ".lua";
            mod.files = { mod.folder_name };
        } else {
            why = "it has no main.lua";
            return std::nullopt;
        }
        for (const auto& [name, bytes_of] : *files) {
            mod.all_files.push_back(name);
            mod.size += bytes_of.size();
        }
        std::istringstream main{ files->at(mod.is_directory ? "main.lua" : mod.folder_name) };
        describe(mod, main);
        mod.bundle = std::make_shared<const std::map<std::string, std::string>>(std::move(*files));
        return mod;
    }

    // The server's mods the bridge named, each checked against its hash.
    Session read_session() {
        Session session;
        const std::optional<std::filesystem::path> folder = environment(b3313_link::folder_variable);
        const std::optional<std::filesystem::path> list = environment(b3313_link::list_variable);
        if (!folder || !list) {
            return session;
        }
        const std::string text = utf8(*list);
        size_t at = 0;
        size_t entries = 0;
        while (at <= text.size()) {
            const size_t end = std::min(text.find('|', at), text.size());
            const std::string entry = text.substr(at, end - at);
            at = end + 1;
            if (entry.empty()) {
                continue;
            }
            // Counted as named, taken or not, so a list however long reads no more bundles than a server offers.
            if (++entries > offers_most) {
                session.troubles.push_back("Some of the server's mods are not run: the bridge named more than a server offers.");
                break;
            }
            const size_t colon = entry.find(':');
            const std::string id = colon == std::string::npos ? std::string{} : entry.substr(colon + 1);
            const std::string_view hex = std::string_view{ entry }.substr(0, colon);
            const std::optional<std::array<uint8_t, 32>> hash = from_hex(hex);
            if (!hash || !is_fit_id(id)) {
                session.troubles.push_back("One of the server's mods is not run: the bridge named it as no mod is named.");
                continue;
            }
            if (std::any_of(session.mods.begin(), session.mods.end(), [&id](const Mod& mod) { return mod.id == id; })) {
                continue;
            }
            std::string why;
            if (std::optional<Mod> mod = session_mod(*folder, hex, *hash, id, why)) {
                session.mods.push_back(std::move(*mod));
            } else {
                session.troubles.push_back("The server's mod " + id + " is not run: " + why + ".");
            }
        }
        return session;
    }

    // Read once: the bridge names them before the game starts.
    const Session& session() {
        static const Session read = read_session();
        return read;
    }
} // namespace

std::optional<std::string> a2ae_lua::modlist::read(const Mod& mod, const std::string& name) {
    if (mod.bundle != nullptr) {
        const auto found = mod.bundle->find(name);
        return found == mod.bundle->end() ? std::nullopt : std::optional<std::string>{ found->second };
    }
    if (!mod.is_directory && name != mod.folder_name) {
        return std::nullopt;
    }
    const std::filesystem::path file =
        mod.is_directory ? mod.path / std::filesystem::path{ std::u8string_view{ reinterpret_cast<const char8_t*>(name.data()), name.size() } } : mod.path;
    std::ifstream in{ file, std::ios::binary };
    if (!in.is_open()) {
        return std::nullopt;
    }
    return std::string{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
}

bool a2ae_lua::modlist::has(const Mod& mod, const std::string& name) {
    if (mod.bundle != nullptr) {
        return mod.bundle->contains(name);
    }
    if (!mod.is_directory) {
        return name == mod.folder_name;
    }
    std::error_code error;
    return std::filesystem::is_regular_file(mod.path / std::filesystem::path{ std::u8string_view{ reinterpret_cast<const char8_t*>(name.data()), name.size() } }, error);
}

std::filesystem::path a2ae_lua::modlist::folder() {
    if (const char* named = getenv("B3313_LUA_MODS")) {
        return named;
    }
    std::error_code error;
    return std::filesystem::current_path(error) / b3313_link::mods_folder;
}

std::vector<Mod> a2ae_lua::modlist::find() {
    std::vector<Mod> mods;
    const std::set<std::string> disabled = read_disabled();
    const std::vector<Mod>& taken = session().mods;
    std::error_code error;
    for (const auto& entry : entries_of(folder())) {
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
            mod.files = { mod.folder_name };
        } else {
            continue;
        }
        // The server's mod of this id runs in its place.
        if (std::any_of(taken.begin(), taken.end(), [&mod](const Mod& server) { return server.id == mod.id; })) {
            continue;
        }
        std::ifstream header{ main, std::ios::binary };
        describe(mod, header);
        count_files(mod);
        mod.enabled = !disabled.contains(mod.id);
        mods.push_back(std::move(mod));
    }
    mods.insert(mods.end(), taken.begin(), taken.end());
    std::sort(mods.begin(), mods.end(), [](const Mod& a, const Mod& b) { return std::tie(a.name, a.id) < std::tie(b.name, b.id); });
    return mods;
}

const std::vector<std::string>& a2ae_lua::modlist::session_troubles() {
    return session().troubles;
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
