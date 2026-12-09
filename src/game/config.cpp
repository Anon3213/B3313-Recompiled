// The settings: RecompFrontend's General, Controls, Graphics, Sound and Mods tabs, with its default bindings, and two
// options of this program's own on the Graphics tab, Hi-res Font and Copy Frames to RAM, each with an Original value
// that plays as the console does. RecompFrontend's own Graphics options carry the rest: Resolution and MS
// Anti-Aliasing (high resolution), Framerate (interpolation to the display's rate, which starts at Original here: see
// the end of init_config) and Aspect Ratio (under Expand RT64 widens the game's 3D by itself; the game's 2D, its pause
// shade and title backdrop among it, stays 4:3 in the middle).
//
// Only options that work are offered. Those whose work was done by sm64-recomp's patches, which this program no longer
// has, are left out or hidden: Input Lag, Level of Detail, Draw Distance, HUD Placement, Rumble Strength, Gyro
// Sensitivity and Mouse Sensitivity. Hi-res Font is src/game/hires_font.cpp, Original by default (the game's own pixel
// art). The program that plays the multiplayer ROMs also has Lua Mods Menu there, the look of the Lua mods' menu
// (src/lua/lua_menu.h).

#include <filesystem>

#include "librecomp/files.hpp"
#include "librecomp/game.hpp"
#include "recompui/config.h"
#include "recompui/renderer.h"
#include "ultramodern/config.hpp"
#include "util/file.h"
#include "sm64.h"
#ifdef A2AE_LIVE
#include "../lua/lua_menu.h"
#endif

namespace {
    enum class HiresFont {
        On,
        Original,
        OptionCount
    };
    const std::vector<recomp::config::ConfigOptionEnumOption> hires_font_options = {
        {HiresFont::On, "On", "On"},
        {HiresFont::Original, "Original", "Original"},
    };
    const std::string hires_font_option = "hires_font";

    enum class CopyFramesToRam {
        Off,
        Original,
        OptionCount
    };
    const std::vector<recomp::config::ConfigOptionEnumOption> copy_frames_to_ram_options = {
        {CopyFramesToRam::Off, "Off", "Off"},
        {CopyFramesToRam::Original, "Original", "Original"},
    };
    const std::string copy_frames_to_ram_option = "copy_frames_to_ram";

#ifdef A2AE_LIVE
    using LuaMenuLook = a2ae_lua::menu::Look;
    const std::vector<recomp::config::ConfigOptionEnumOption> lua_menu_options = {
        {LuaMenuLook::Pause, "Pause", "Pause"},
        {LuaMenuLook::Recompiled, "Recompiled", "Recompiled"},
        {LuaMenuLook::B3313, "B3313", "B3313"},
    };
    const std::string lua_menu_option = "lua_menu_look";
#endif
}

void sm64::init_config() {
    std::filesystem::path app_dir = recompui::file::get_app_folder_path();
    if (!app_dir.empty()) {
        std::filesystem::create_directories(app_dir);
    }

    recompui::config::GeneralTabOptions general_options{};
    // None of the three has anything to drive: A2AE has no rumble code (no osMotor call), and nothing reads the gyro's
    // or the mouse's movement (RecompFrontend's get_gyro_deltas and get_mouse_deltas are called by no one). A Mouse
    // Sensitivity above 0 would even capture the cursor while the game runs, for nothing.
    general_options.has_rumble_strength = false;
    general_options.has_gyro_sensitivity = false;
    general_options.has_mouse_sensitivity = false;
    recompui::config::create_general_tab(general_options);
    recompui::config::create_controls_tab();

    recomp::config::Config& graphics = recompui::config::create_graphics_tab();
    // HUD Placement only tells RT64 how far out to put rectangles the game aligns to an edge with RT64's extended
    // display list commands, which the game's own code never issues, so it changes nothing. RecompFrontend always adds
    // it; hidden, it stays in graphics.json and on RT64 as it was.
    graphics.update_option_hidden(recompui::config::graphics::options::hr_option, true);
    sm64::init_hires_font();
    graphics.add_enum_option(
        hires_font_option,
        "Hi-res Font",
        "The HUD, the power meter and the letters of the dialogs and menus, smoothed from the game's own pixel art "
        "(each upscaled four times when it is first drawn, and kept in the app folder)."
        "<br/>"
        "<b>On:</b> smooth at any resolution. <b>Original:</b> the game's own texels, as blocks at high resolution.",
        hires_font_options,
        HiresFont::Original
    );
    graphics.add_option_change_callback(hires_font_option,
        [](recomp::config::ConfigValueVariant cur_value, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            sm64::set_hires_font(static_cast<HiresFont>(std::get<uint32_t>(cur_value)) == HiresFont::On);
        });

    // The game never reads a frame back from memory (no screen samples a framebuffer, nothing writes into one), so
    // the copy RT64 makes of every frame into RDRAM, a second draw of it at 320x240, is work nothing uses. Still, it
    // is an option, in case a mod or an unknown path needs it. The render context reads it when it is made, at
    // startup after this loads, so a change takes effect on the next start. Its default is set here first: a first
    // start has no graphics.json, and then loading calls no callback, which would leave RT64's own default (on).
    recompui::renderer::set_render_to_ram(false);
    graphics.add_enum_option(
        copy_frames_to_ram_option,
        "Copy Frames to RAM",
        "Whether every frame is also copied back into the console's memory, as the N64 leaves it there for the game "
        "to read. The copy is a second draw of each frame at 320x240."
        "<br/>"
        "<b>Off:</b> no copy. The game doesn't read its frames back. "
        "<b>Original:</b> every frame is copied, as on the console."
        "<br/>"
        "Takes effect the next time the game is started.",
        copy_frames_to_ram_options,
        CopyFramesToRam::Off
    );
    graphics.add_option_change_callback(copy_frames_to_ram_option,
        [](recomp::config::ConfigValueVariant cur_value, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            recompui::renderer::set_render_to_ram(
                static_cast<CopyFramesToRam>(std::get<uint32_t>(cur_value)) == CopyFramesToRam::Original);
        });

#ifdef A2AE_LIVE
    graphics.add_enum_option(
        lua_menu_option,
        "Lua Mods Menu",
        "The look of the Lua mods' menu (F2, or L while paused)."
        "<br/>"
        "<b>Pause:</b> the game's pause screen, its titles in the game's own HUD letters. "
        "<b>Recompiled:</b> this program's own menus. "
        "<b>B3313:</b> the colours drained, the HUD's letters in greys.",
        lua_menu_options,
        LuaMenuLook::Pause
    );
    graphics.add_option_change_callback(lua_menu_option,
        [](recomp::config::ConfigValueVariant cur_value, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            a2ae_lua::menu::set_look(static_cast<LuaMenuLook>(std::get<uint32_t>(cur_value)));
        });
#endif

    recompui::config::create_sound_tab();
    recompui::config::create_mods_tab();

    // Framerate starts at Original, the game's own 30 frames a second, where RecompFrontend's default is Display:
    // drawing frames between the game's needs the scene tagged for RT64's interpolation, which the game's own code
    // does not do, so between frames Mario's parts, the sky's wrap and snow may jump. A
    // player may still choose Display or Manual. RecompFrontend's default can only be set where it adds the option,
    // so it is set here instead, on a first start alone: with no graphics.json (nor its backup), loading saves the
    // defaults, and this saves Original over them, which applies it to the renderer (the tab's save callback).
    // Afterwards the saved file is the player's choice.
    const std::filesystem::path graphics_file =
        recomp::get_config_path() / (recompui::config::graphics::id + ".json");
    const bool first_start =
        !std::filesystem::exists(graphics_file) && !recomp::open_input_backup_file(graphics_file).good();

    recompui::config::finalize();

    if (first_start) {
        // Asked for again: `graphics` above is an element of RecompFrontend's vector of tabs, which adding the Sound
        // and Mods tabs may have moved, so it may point at freed memory now.
        recomp::config::Config& loaded_graphics = recompui::config::get_graphics_config();
        loaded_graphics.set_option_value(recompui::config::graphics::options::rr_option,
            static_cast<uint32_t>(ultramodern::renderer::RefreshRate::Original));
        loaded_graphics.save_config();
    }
}
