// The start screen (start_menu.h). All of it runs on the renderer's thread but the file picker's answer.

#include "start_menu.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "recompui/recompui.h"
#include "recompui/renderer.h"
#include "util/file.h"

#include "../main/games.hpp"
#include "lua_menu.h"
#include "lua_modlist.h"

namespace {
    namespace menu = a2ae_lua::menu;
    namespace modlist = a2ae_lua::modlist;

    constexpr float mark_width = 480; // in recompui's units, a 1080th of the window's height
    constexpr float mark_left = 51;   // in hundredths of the window's width
    constexpr float mark_opacity = 0.35F;

    menu::Contents contents;
    std::atomic<bool> stored = false; // a ROM was stored since the menu was last told

    const recomp::GameEntry* game_of(const std::u8string& id) {
        const auto found = std::find_if(supported_games.begin(), supported_games.end(), [&id](const recomp::GameEntry& game) { return game.game_id == id; });
        return found == supported_games.end() ? nullptr : &*found;
    }

    // What the Play button starts: the game whose ROM was stored last. RecompFrontend lists that game's texture packs.
    void note_game() {
        const recomp::GameEntry* game = game_of(b3313_games::latest_stored());
        contents.play = game == nullptr ? std::string{} : game->display_name;
        recompui::update_game_mod_id(game == nullptr ? supported_games.front().mod_game_id : game->mod_game_id);
    }

    void note_mods() {
        contents.mods.clear();
        for (const modlist::Mod& mod : modlist::find()) {
            a2ae_lua::overlay::ModRow row;
            row.id = mod.id;
            row.name = mod.name;
            row.description = mod.description;
            row.category = mod.category;
            row.enabled = mod.enabled;
            contents.mods.push_back(std::move(row));
        }
    }

    // As when the game runs, a mod switched on switches off those it cannot run with.
    void switch_mod(const std::string& id) {
        const std::vector<modlist::Mod> mods = modlist::find();
        const auto found = std::find_if(mods.begin(), mods.end(), [&id](const modlist::Mod& mod) { return mod.id == id; });
        if (found == mods.end()) {
            return;
        }
        const bool on = !found->enabled;
        contents.switched.clear();
        modlist::set_enabled(id, on);
        for (const modlist::Mod& other : mods) {
            if (on && other.id != id && other.enabled && !modlist::shared_tag(*found, other).empty()) {
                modlist::set_enabled(other.id, false);
                contents.switched += (contents.switched.empty() ? "Switched off, as they do not run together: " : ", ") + other.name;
            }
        }
        note_mods();
        menu::update(contents);
    }

    // The picker answers on a thread of its own.
    void pick_rom() {
        // NOLINTNEXTLINE(bugprone-exception-escape): only telling the player of an error may throw, out of memory.
        recompui::file::open_file_dialog([](bool picked, const std::filesystem::path& path) {
            if (!picked) {
                return;
            }
            // Reading a ROM may run out of memory or meet a file system error, which would end the program from here.
            try {
                if (const b3313_games::Stored result = b3313_games::store_rom(path); result.error != recomp::RomValidationError::Good) {
                    menu::tell("Load ROM", b3313_games::rom_error_text(result.error));
                } else {
                    stored.store(true);
                }
            } catch (const std::exception& error) {
                menu::tell("Load ROM", error.what());
            }
        });
    }

    void take(const menu::Action& action) {
        switch (action.what) {
        case menu::Action::What::Play:
            if (const std::u8string game = b3313_games::latest_stored(); !game.empty()) {
                b3313_games::start(game);
            }
            break;
        case menu::Action::What::LoadRom: pick_rom(); break;
        case menu::Action::What::Switch: switch_mod(action.id); break;
        default: break; // the rest is for a game that runs
        }
    }
} // namespace

void a2ae_lua::start_menu::prepare() {
    contents.before_game = true;
    note_game();
    // The launcher is only what is behind the menu: the program's mark, beside where the menu stands.
    recompui::LauncherMenu* behind = recompui::get_launcher_menu();
    behind->remove_default_title();
    recompui::Svg* mark = behind->set_launcher_background_svg("icons/B3313.svg");
    mark->set_width(mark_width);
    mark->set_left(mark_left, recompui::Unit::Percent);
    mark->set_opacity(mark_opacity);
    recompui::ContextId launcher = recompui::get_launcher_context_id();
    launcher.set_captures_input(false);
    launcher.set_captures_mouse(false);
}

void a2ae_lua::start_menu::frame() {
    const recompui::ContextId launcher = recompui::try_close_current_context(); // one is open at a time
    if (!menu::shown()) {
        note_mods();
        menu::show(contents);
    } else if (stored.exchange(false)) {
        note_game();
        menu::update(contents);
    }
    for (const menu::Action& action : menu::take_actions()) {
        take(action);
    }
    recompui::ContextId{ launcher }.open();
}
