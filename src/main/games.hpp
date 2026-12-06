#ifndef B3313_GAMES_HPP
#define B3313_GAMES_HPP

// The games the program plays (games.cpp): the runtime's entries for them, the launcher's buttons, and the choice of
// which game a ROM is.

#include <filesystem>
#include <string>
#include <vector>

#include "librecomp/game.hpp"
#include "recompui/recompui.h"

// The runtime's entries for the games, by the name RecompFrontend's launcher reads them by.
extern std::vector<recomp::GameEntry> supported_games;

namespace b3313_games {
    // What storing a ROM came to: the game it was stored as, or, when it is none of them, the error that says the
    // most about it.
    struct Stored {
        recomp::RomValidationError error;
        std::u8string game_id;
    };

    // Stores the ROM at `path` as the game it is, which the runtime tells by its hash, so that the game starts from
    // it.
    Stored store_rom(const std::filesystem::path& path);

    // A sentence for the player on why the ROM was not taken.
    const char* rom_error_text(recomp::RomValidationError error);

    // Starts the game, as its button in the launcher does.
    void start(const std::u8string& game_id);

    // The game whose ROM was stored last, which the launcher's Play button and --boot start, or nothing if none is.
    std::u8string latest_stored();

    // The launcher's buttons: Play for the game whose ROM was stored last, Load ROM, Controls, Settings, Mods and
    // Exit.
    void add_launcher_options(recompui::LauncherMenu* menu);

#ifdef A2AE_LIVE
    // What is wrong with any game's configuration and its syms file (live_recomp.cpp's check_configuration), or
    // nothing.
    std::string check_configurations();
#endif
} // namespace b3313_games

#endif
