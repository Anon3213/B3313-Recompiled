// The games the program plays: the runtime's entries for them (supported_games), the launcher's buttons, and the
// choice of which game a ROM is.
//
// The multiplayer programs play the multiplayer ROMs B3313 Extended Multiplayer builds: the load-time program each
// version's, whose code it recompiles by that version's own configuration, and the ahead-of-time one A2AE's alone,
// whose code it is built with. The plain build plays plain A2AE. The runtime tells which game a ROM is by its hash,
// and keeps each game's stored ROM and save apart by its game id.

#include "games.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "icon_bytes.h"
#include "librecomp/game.hpp"
#include "recomp.h"
#include "recompui/recompui.h"
#include "util/file.h"
#include "xxHash/xxh3.h"

#ifdef A2AE_LIVE
#include "live_recomp.hpp" // get_entrypoint_address, among others
#else
gpr get_entrypoint_address(); // the ahead-of-time build's code defines it
#endif

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx);

namespace {
#ifdef A2AE_MULTIPLAYER
    // A version of B3313 and the multiplayer ROM Extended Multiplayer builds for it.
    struct Version {
        // The ROM's XXH3, from <version>-mp.toml's [rom] table (CMakeLists.txt).
        uint64_t rom_hash;
        // The version's name in Extended Multiplayer's words, which the runtime shows.
        const char* name;
        // The name the launcher's Play button gives it, short enough for the button.
        const char* short_name;
        // The name in the ROM's header, by which the runtime tells another version of the game from another game.
        const char* internal_name;
        // What the runtime keeps the stored ROM and the save by (saves/<game id>.bin).
        const char8_t* game_id;
        const char* mod_game_id;
        // The configuration the load-time program recompiles the ROM's code by, read from its working directory.
        const char* configuration;
    };

    // A2AE's game id is the one the first release had, so its players keep their saves.
    constexpr std::array versions = {
        Version{
            .rom_hash = A2AE_MP_ROM_HASH,
            .name = "Unabandoned A2 Anniversary Edition",
            .short_name = "A2AE",
            .internal_name = "BUILD 3313",
            .game_id = u8"b3313.a2ae.mp",
            .mod_game_id = "b3313a2aemp",
            .configuration = "a2ae-mp.toml",
        },
#ifdef A2AE_LIVE
        Version{
            .rom_hash = V102H3_MP_ROM_HASH,
            .name = "1.0.2 hotfix 3",
            .short_name = "1.0.2",
            .internal_name = "ULTRA 64 MARIO BROS",
            .game_id = u8"b3313.v102h3.mp",
            .mod_game_id = "b3313v102h3mp",
            .configuration = "v102h3-mp.toml",
        },
        Version{
            .rom_hash = V102H3UA_MP_ROM_HASH,
            .name = "1.0.2 hotfix 3 with Unabandoned tweaks",
            .short_name = "1.0.2 Unabandoned",
            .internal_name = "ULTRA 64 MARIO BROS",
            .game_id = u8"b3313.v102h3ua.mp",
            .mod_game_id = "b3313v102h3uamp",
            .configuration = "v102h3ua-mp.toml",
        },
#endif
    };

    using InitCallback = void (*)(uint8_t*, recomp_context*);

#ifdef A2AE_LIVE
    // versions[index]'s on_init_callback: its code recompiled by its own configuration before the game starts.
    template <std::size_t index>
    void recompile(uint8_t* rdram, recomp_context* ctx) {
        a2ae_live::on_init(versions.at(index).configuration, rdram, ctx);
    }

    template <std::size_t... index>
    constexpr std::array<InitCallback, sizeof...(index)> recompilers(std::index_sequence<index...> /*unused*/) {
        return { recompile<index>... };
    }

    constexpr std::array<InitCallback, versions.size()> on_init_callbacks =
        recompilers(std::make_index_sequence<versions.size()>{});
#else
    // The ahead-of-time program's code is built in: nothing to do before the game starts.
    constexpr std::array<InitCallback, versions.size()> on_init_callbacks{};
#endif

    std::vector<recomp::GameEntry> make_games() {
        std::vector<recomp::GameEntry> games;
        for (std::size_t index = 0; index < versions.size(); index++) {
            const Version& version = versions.at(index);
            games.push_back({
                .rom_hash = version.rom_hash,
                .internal_name = version.internal_name,
                .display_name = std::string{ "B3313 " } + version.name,
                .game_id = version.game_id,
                .mod_game_id = version.mod_game_id,
                .save_type = recomp::SaveType::Eep4k,
                .thumbnail_bytes = std::span<const char>(icon_bytes),
                .is_enabled = true,
                .entrypoint_address = get_entrypoint_address(),
                .entrypoint = recomp_entrypoint,
                .on_init_callback = on_init_callbacks.at(index),
            });
        }
        return games;
    }

    const char* short_name(const std::u8string& game_id) {
        for (const Version& version : versions) {
            if (version.game_id == game_id) {
                return version.short_name;
            }
        }
        return "";
    }
#else
    std::vector<recomp::GameEntry> make_games() {
        return {
            {
                // XXH3 of B3313 A2AE, unshifted (the multiplayer project's Bee/a2ae.z64), SHA-1
                // 781ea1eff362728d9a5bad361c3e050caeeff4c5.
                .rom_hash = 0x5b61275304d2ab88ULL,
                .internal_name = "BUILD 3313",
                .display_name = "B3313 A2AE",
                .game_id = u8"b3313.a2ae",
                .mod_game_id = "b3313a2ae",
                .save_type = recomp::SaveType::Eep4k,
                .thumbnail_bytes = std::span<const char>(icon_bytes),
                .is_enabled = true,
                .entrypoint_address = get_entrypoint_address(),
                .entrypoint = recomp_entrypoint,
            },
        };
    }

    const char* short_name(const std::u8string& /*game_id*/) {
        return "";
    }
#endif

    // The Play button's title for the game: Start Game while the program plays one game.
    std::string play_title(const std::u8string& game_id) {
        if (supported_games.size() == 1) {
            return "Start Game";
        }
        return std::string{ "Play " } + short_name(game_id);
    }

    // How much an error tells the player of a ROM that is none of the games: that it is the game in another version
    // tells the most.
    int telling(recomp::RomValidationError error) {
        switch (error) {
        case recomp::RomValidationError::IncorrectVersion: return 3;
        case recomp::RomValidationError::NotYet: return 2;
        case recomp::RomValidationError::IncorrectRom: return 1;
        default: return 0;
        }
    }

    const recomp::GameEntry* game_of(const std::u8string& game_id) {
        for (const recomp::GameEntry& game : supported_games) {
            if (game.game_id == game_id) {
                return &game;
            }
        }
        return nullptr;
    }

    // Makes the Play button `play` start the game, and shows it.
    void show_play(recompui::GameOption* play, const std::u8string& game_id) {
        play->set_title(play_title(game_id));
        // NOLINTNEXTLINE(bugprone-exception-escape): starting the game may throw only out of memory.
        play->set_callback([game_id] { b3313_games::start(game_id); });
        play->display_show();
    }

    // Stores the ROM at `path` and makes the Play button start its game, or tells the player why it was not taken.
    void store_picked(recompui::GameOption* play, const std::filesystem::path& path) {
        const b3313_games::Stored stored = b3313_games::store_rom(path);
        if (stored.error != recomp::RomValidationError::Good) {
            recompui::message_box(b3313_games::rom_error_text(stored.error));
            return;
        }
        // As RecompFrontend's own Load ROM changes its button, with the launcher's context open.
        recompui::ContextId launcher = recompui::get_launcher_context_id();
        const bool opened = launcher.open_if_not_already();
        show_play(play, stored.game_id);
        play->focus();
        if (opened) {
            launcher.close();
        }
    }

    // Load ROM: the player picks a ROM, which is stored as the game it is.
    void load_rom(recompui::GameOption* play) {
        // NOLINTNEXTLINE(bugprone-exception-escape): only telling the player of an error may throw, out of memory.
        recompui::file::open_file_dialog([play](bool picked, const std::filesystem::path& path) {
            if (!picked) {
                return;
            }
            // Reading a ROM may run out of memory or meet a file system error, which would end the program from here.
            try {
                store_picked(play, path);
            } catch (const std::exception& error) {
                recompui::message_box(error.what());
            }
        });
    }

    // The ROM at `path` as recomp::select_rom stores it, padded to whole words and in the N64's byte order (it takes a
    // ROM in either byte-swapped order too), or nothing if the file cannot be read or is no ROM. The hash it is told
    // apart by is of these bytes.
    std::vector<uint8_t> rom_as_stored(const std::filesystem::path& path) {
        std::ifstream file{ path, std::ios::binary };
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(path, error);
        if (!file || error || size < 4) {
            return {};
        }
        std::vector<uint8_t> rom((size + 3) & ~std::uintmax_t{ 3 });
        if (!file.read(reinterpret_cast<char*>(rom.data()), static_cast<std::streamsize>(size))) {
            return {};
        }
        // Which byte of each word is the first, found by the ROM's first word, 80 37 12 40.
        std::size_t swap = 0;
        if (rom[0] == 0x80 && rom[1] == 0x37 && rom[2] == 0x12 && rom[3] == 0x40) {
            swap = 0;
        } else if (rom[3] == 0x80 && rom[2] == 0x37 && rom[1] == 0x12 && rom[0] == 0x40) {
            swap = 3;
        } else if (rom[1] == 0x80 && rom[0] == 0x37 && rom[3] == 0x12 && rom[2] == 0x40) {
            swap = 1;
        } else {
            return {};
        }
        if (swap != 0) {
            for (std::size_t word = 0; word < rom.size(); word += 4) {
                const std::array<uint8_t, 4> bytes{ rom[word], rom[word + 1], rom[word + 2], rom[word + 3] };
                for (std::size_t i = 0; i < 4; i++) {
                    rom[word + (i ^ swap)] = bytes.at(i);
                }
            }
        }
        return rom;
    }

    // Whether the file at `path` holds exactly `rom`.
    bool holds(const std::filesystem::path& path, std::span<const uint8_t> rom) {
        std::error_code error;
        if (std::filesystem::file_size(path, error) != rom.size() || error) {
            return false;
        }
        std::ifstream file{ path, std::ios::binary };
        std::vector<char> piece(std::size_t{ 1 } << 20);
        for (std::size_t at = 0; at < rom.size(); at += piece.size()) {
            const std::size_t length = std::min(piece.size(), rom.size() - at);
            if (!file.read(piece.data(), static_cast<std::streamsize>(length)) ||
                std::memcmp(piece.data(), rom.subspan(at).data(), length) != 0) {
                return false;
            }
        }
        return true;
    }

    // Stores the ROM at `path` as each game in turn, which the runtime does by reading and hashing the whole file
    // each time, and gives the game it is, or the error that tells the player the most.
    b3313_games::Stored store_as_any(const std::filesystem::path& path) {
        recomp::RomValidationError best = recomp::RomValidationError::OtherError;
        for (const recomp::GameEntry& game : supported_games) {
            const recomp::RomValidationError error = recomp::select_rom(path, game.game_id);
            if (error == recomp::RomValidationError::Good) {
                return { .error = error, .game_id = game.game_id };
            }
            if (error == recomp::RomValidationError::FailedToOpen || error == recomp::RomValidationError::NotARom) {
                return { .error = error, .game_id = {} }; // the same for every game
            }
            if (telling(error) > telling(best)) {
                best = error;
            }
        }
        return { .error = best, .game_id = {} };
    }
} // namespace

// RecompFrontend reads the games from this global. Making it may throw only out of memory, before the program runs.
// NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
std::vector<recomp::GameEntry> supported_games = make_games();

namespace b3313_games {
    Stored store_rom(const std::filesystem::path& path) {
        // The ROM is read and hashed once here, as the runtime would read and hash it for every game it tries: 96 MB
        // for each 1.0.2 version. Only a ROM that is none of the games goes through them all, for the error.
        const std::vector<uint8_t> rom = rom_as_stored(path);
        const uint64_t hash = XXH3_64bits(rom.data(), rom.size());
        const auto game = std::ranges::find_if(
            supported_games, [&](const recomp::GameEntry& entry) { return !rom.empty() && entry.rom_hash == hash; });
        if (game == supported_games.end()) {
            return store_as_any(path);
        }
        // The runtime would write the stored copy anew, though it holds this ROM already whenever the same one is
        // started again, as the multiplayer panel starts it. Its time is still made now: it says which game's ROM was
        // stored last (latest_stored).
        const std::filesystem::path stored = recomp::get_config_path() / game->stored_filename();
        if (holds(stored, rom)) {
            std::error_code error;
            std::filesystem::last_write_time(stored, std::filesystem::file_time_type::clock::now(), error);
            if (!error) {
                return { .error = recomp::RomValidationError::Good, .game_id = game->game_id };
            }
        }
        const recomp::RomValidationError error = recomp::select_rom(path, game->game_id);
        return { .error = error, .game_id = error == recomp::RomValidationError::Good ? game->game_id : u8"" };
    }

    const char* rom_error_text(recomp::RomValidationError error) {
        switch (error) {
        case recomp::RomValidationError::FailedToOpen: return "The file could not be read.";
        case recomp::RomValidationError::NotARom: return "The file is not an N64 ROM.";
        case recomp::RomValidationError::IncorrectVersion:
        case recomp::RomValidationError::NotYet:
            return "This ROM and this program do not match: it plays only the multiplayer ROMs that the matching "
                   "version of B3313 Extended Multiplayer's panel builds. If the panel built this one, update B3313 "
                   "Recompiled or Extended Multiplayer so that the two match.";
        case recomp::RomValidationError::IncorrectRom: return "This ROM is not B3313.";
        default: return "The ROM could not be stored.";
        }
    }

    void start(const std::u8string& game_id) {
        if (const recomp::GameEntry* game = game_of(game_id); game != nullptr) {
            recompui::update_game_mod_id(game->mod_game_id);
        }
        recomp::start_game(game_id, {});
        recompui::hide_all_contexts();
    }

    std::u8string latest_stored() {
        // The runtime writes a game's stored ROM anew each time one is loaded, so the file's time is when it was.
        std::u8string latest;
        auto latest_time = std::filesystem::file_time_type::min();
        for (const recomp::GameEntry& game : supported_games) {
            if (!recomp::is_rom_valid(game.game_id)) {
                continue;
            }
            std::error_code error;
            const auto time =
                std::filesystem::last_write_time(recomp::get_config_path() / game.stored_filename(), error);
            if (latest.empty() || (!error && time > latest_time)) {
                latest = game.game_id;
                latest_time = error ? std::filesystem::file_time_type::min() : time;
            }
        }
        return latest;
    }

    void add_launcher_options(recompui::LauncherMenu* menu) {
        const recomp::GameEntry& first = supported_games.front();
        recompui::GameOptionsMenu* options =
            menu->init_game_options_menu(first.game_id, first.mod_game_id, first.display_name, first.thumbnail_bytes);
        // One Play button, for the game whose ROM was loaded last, so that the menu keeps its size however many are
        // stored; loading another ROM turns it to that game. It is hidden while no ROM is stored.
        recompui::GameOption* play = options->add_option("", [] {});
        recompui::GameOption* load = options->add_option("Load ROM", [play] { load_rom(play); });
        recompui::GameOption* focused = load;
        if (const std::u8string stored = latest_stored(); !stored.empty()) {
            show_play(play, stored);
            focused = play;
        } else {
            play->display_hide();
        }
        focused->set_as_primary_focus(true);
        recompui::get_current_context().set_autofocus_element(focused);
        // As RecompFrontend's add_default_options goes on.
        options->add_setup_controls_option();
        options->add_settings_option();
#ifndef __EMSCRIPTEN__
        options->add_mods_option();
        options->add_exit_option();
#endif
    }

#ifdef A2AE_LIVE
    std::string check_configurations() {
        for (const Version& version : versions) {
            if (std::string wrong = a2ae_live::check_configuration(version.configuration, version.rom_hash);
                !wrong.empty()) {
                return wrong;
            }
        }
        return {};
    }
#endif
} // namespace b3313_games
