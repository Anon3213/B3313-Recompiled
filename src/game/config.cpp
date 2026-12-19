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
// (src/lua/lua_theme.h). Input Lag is not missed: with Framerate at Original RT64 shows each frame about 3 ms after the
// game reads the controller (RECOMP_LATENCY_LOG, lib-patches/README.md), so swapping to a newer framebuffer would gain
// nothing.
//
// Every build has the gamepad's settings on the General tab (add_pad_options): each stick's response, the press points
// of a trigger and a stick, and the button glyphs.

#include <array>
#include <filesystem>

#include "librecomp/files.hpp"
#include "librecomp/game.hpp"
#include "recompinput/recompinput.h"
#include "recompui/config.h"
#include "recompui/recompui.h"
#include "recompui/renderer.h"
#include "ultramodern/config.hpp"
#include "util/file.h"
#include "sm64.h"
#ifdef A2AE_LIVE
#include "../lua/lua_theme.h"
#include "../lua/risky_settings.h"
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

    const std::vector<recomp::config::ConfigOptionEnumOption> detail_options = {
        {sm64::Detail::Original, "Original", "Original"},
        {sm64::Detail::High, "High", "High"},
        {sm64::Detail::Highest, "Highest", "Highest"},
    };
    const std::string detail_option = "level_of_detail";

    constexpr const char* music_volume_option = "music_volume";
    constexpr const char* effects_volume_option = "effects_volume";
    constexpr const char* mute_option = "mute_in_background";
    constexpr const char* sound_output_option = "sound_output";

    // How the gamepad reads, in every build (RecompFrontend's recompinput applies it): each stick's response
    // (recompinput/stick_response.h says what each part does), and how far a trigger or a stick's axis must go to press
    // a button bound to it. The left stick's deadzone is RecompFrontend's own option, kept under its id
    // (joystick_deadzone) so a value saved before stays; the right stick's reaches the free camera only, the C buttons
    // going by the stick's press point.
    struct StickResponseIds {
        const char* deadzone;
        const char* range;
        const char* curve;
        const char* anti_deadzone;
        const char* sensitivity;
    };
    constexpr std::array<StickResponseIds, 2> stick_response_options{ {
        { "joystick_deadzone", "left_stick_range", "left_stick_curve", "left_stick_anti_deadzone", "left_stick_sensitivity" },
        { "right_stick_deadzone", "right_stick_range", "right_stick_curve", "right_stick_anti_deadzone", "right_stick_sensitivity" },
    } };
    constexpr const char* trigger_press_option = "trigger_press_point";
    constexpr const char* stick_press_option = "stick_press_point";
    constexpr const char* glyphs_option = "button_glyphs";

    void tell_pad_response() {
        recomp::config::Config& general = recompui::config::get_general_config();
        const auto share = [&general](const char* id) { return static_cast<float>(std::get<double>(general.get_option_value(id)) / 100); };
        for (int stick = 0; stick < 2; stick++) {
            const StickResponseIds& ids = stick_response_options.at(stick);
            recompinput::set_stick_response(stick, { .deadzone = share(ids.deadzone),
                                                     .range = share(ids.range),
                                                     .anti_deadzone = share(ids.anti_deadzone),
                                                     .curve = share(ids.curve),
                                                     .sensitivity = share(ids.sensitivity) });
        }
        recompinput::set_press_thresholds(share(trigger_press_option), share(stick_press_option));
    }

    // After RecompFrontend's general tab, whose Left Stick: Deadzone this follows too.
    void add_pad_options(recomp::config::Config& general) {
        using recomp::config::ConfigValueVariant;
        using recomp::config::OptionChangeContext;
        general.add_number_option(stick_response_options[1].deadzone, "Right Stick: Deadzone",
                                  "How far the right stick must be pushed from the middle before it turns the free camera at all. "
                                  "It is measured round the middle, so a push keeps its direction.",
                                  0, 50, 1, 0, true, 16);
        for (int stick = 0; stick < 2; stick++) {
            const StickResponseIds& ids = stick_response_options.at(stick);
            const std::string side = stick == 0 ? "Left Stick: " : "Right Stick: ";
            general.add_number_option(ids.range, side + "Range",
                                      "How far the stick must be pushed to read as pushed all the way. Lower it for a stick that "
                                      "never quite reaches its edge.",
                                      50, 100, 1, 0, true, 100);
            general.add_number_option(ids.curve, side + "Curve",
                                      "How a push grows from the deadzone to full. 100% grows evenly; more is gentler near the "
                                      "middle, for finer small pushes, and less is quicker there.",
                                      50, 300, 5, 0, true, 100);
            general.add_number_option(ids.anti_deadzone, side + "Minimum",
                                      "The smallest push past the deadzone already reads this much, to step over a deadzone of "
                                      "the game's own (an anti-deadzone).",
                                      0, 50, 1, 0, true, 0);
            general.add_number_option(ids.sensitivity, side + "Sensitivity",
                                      "Scales what the stick reads. Above 100% it reads full before it is pushed all the way; "
                                      "below, it never reads full, for a lower top speed.",
                                      25, 200, 5, 0, true, 100);
        }
        general.add_number_option(trigger_press_option, "Trigger Press Point",
                                  "How far a trigger must be pulled to press the button bound to it (Z, by default).", 10, 90, 5, 0,
                                  true, 25);
        general.add_number_option(stick_press_option, "Stick Press Point",
                                  "How far a stick must be pushed along an axis to press a button bound to it (the right stick's "
                                  "C buttons, by default).",
                                  10, 90, 5, 0, true, 50);
        for (const StickResponseIds& ids : stick_response_options) {
            for (const char* id : { ids.deadzone, ids.range, ids.curve, ids.anti_deadzone, ids.sensitivity }) {
                general.add_option_change_callback(id, [](ConfigValueVariant, ConfigValueVariant, OptionChangeContext) { tell_pad_response(); });
            }
        }
        for (const char* id : { trigger_press_option, stick_press_option }) {
            general.add_option_change_callback(id, [](ConfigValueVariant, ConfigValueVariant, OptionChangeContext) { tell_pad_response(); });
        }
        using recompinput::GlyphStyle;
        general.add_enum_option(glyphs_option, "Button Glyphs",
                                "How the controller's buttons are pictured in the menus. Auto pictures them as the controller "
                                "last connected or pressed labels them, where it knows the kind.",
                                std::vector<recomp::config::ConfigOptionEnumOption>{ { GlyphStyle::Auto, "Auto", "Auto" },
                                                                                     { GlyphStyle::Xbox, "Xbox", "Xbox" },
                                                                                     { GlyphStyle::PlayStation, "PlayStation", "PlayStation" },
                                                                                     { GlyphStyle::Nintendo, "Nintendo", "Nintendo" },
                                                                                     { GlyphStyle::Plain, "Plain", "Plain" } },
                                GlyphStyle::Auto);
        general.add_option_change_callback(glyphs_option, [](ConfigValueVariant now, ConfigValueVariant, OptionChangeContext) {
            recompinput::set_glyph_style(static_cast<GlyphStyle>(std::get<uint32_t>(now)));
        });
    }

#ifdef A2AE_LIVE
    constexpr const char* camera_option = "free_camera";
    constexpr const char* camera_mouse_option = "camera_mouse";
    constexpr const char* camera_speed_x_option = "camera_speed_x";
    constexpr const char* camera_speed_y_option = "camera_speed_y";
    constexpr const char* camera_invert_x_option = "camera_invert_x";
    constexpr const char* camera_invert_y_option = "camera_invert_y";
    constexpr const char* camera_l_option = "camera_l_centers";
    constexpr const char* camera_dpad_option = "camera_dpad";
    constexpr const char* camera_collision_option = "camera_collision";
    constexpr std::array<const char*, 9> camera_options{ camera_option,          camera_mouse_option,    camera_speed_x_option,
                                                         camera_speed_y_option,  camera_invert_x_option, camera_invert_y_option,
                                                         camera_l_option,        camera_dpad_option,     camera_collision_option };

    // The sticks' turns and inversions, and whether gamepads are read: RecompFrontend's recompinput reads them.
    constexpr std::array<const char*, 6> stick_options{ "left_stick_rotate",  "left_stick_invert_x",  "left_stick_invert_y",
                                                        "right_stick_rotate", "right_stick_invert_x", "right_stick_invert_y" };
    constexpr const char* gamepads_off_option = "disable_gamepads";

    void tell_sticks() {
        recomp::config::Config& general = recompui::config::get_general_config();
        const auto flag = [&general](const char* id) { return std::get<bool>(general.get_option_value(id)); };
        for (int stick = 0; stick < 2; stick++) {
            const size_t first = static_cast<size_t>(stick) * 3;
            recompinput::set_stick_transform(stick, flag(stick_options.at(first)), flag(stick_options.at(first + 1)), flag(stick_options.at(first + 2)));
        }
    }

    // The free camera as the General tab has it now.
    void tell_camera() {
        recomp::config::Config& general = recompui::config::get_general_config();
        const auto flag = [&general](const char* id) { return std::get<bool>(general.get_option_value(id)); };
        const auto speed = [&general](const char* id) { return static_cast<float>(std::get<double>(general.get_option_value(id)) / 100); };
        sm64::set_free_camera({ .on = flag(camera_option),
                                .mouse = flag(camera_mouse_option),
                                .speed_across = speed(camera_speed_x_option),
                                .speed_up = speed(camera_speed_y_option),
                                .invert_across = flag(camera_invert_x_option),
                                .invert_up = flag(camera_invert_y_option),
                                .l_centers = flag(camera_l_option),
                                .dpad = flag(camera_dpad_option),
                                .collision = flag(camera_collision_option) });
    }

    // The menu's own settings (src/lua/lua_theme.h), which it has in panels of its own as well.
    void add_menu_options(recomp::config::Config& general) {
        namespace theme = a2ae_lua::theme;
        using recomp::config::ConfigValueVariant;
        using recomp::config::OptionChangeContext;
        std::vector<recomp::config::ConfigOptionEnumOption> themes;
        for (uint32_t at = 0; at < theme::count; at++) {
            themes.emplace_back(at, theme::themes.at(at).key, theme::themes.at(at).name);
        }
        general.add_enum_option(theme::theme_option, "Menu Theme",
                                "The colours of the menu over the game (F2, or L while paused) and of the list of players.", themes, theme::first_theme);
        general.add_option_change_callback(theme::theme_option, [](ConfigValueVariant now, ConfigValueVariant, OptionChangeContext) {
            a2ae_lua::theme::set(std::get<uint32_t>(now));
        });
        general.add_enum_option(theme::scale_option, "Menu Scale", "How large the menus are drawn, of their size for the window's height.",
                                std::vector<recomp::config::ConfigOptionEnumOption>{ { 0u, "Half", "x0.5" },
                                                                                     { 1u, "ThreeQuarters", "x0.75" },
                                                                                     { 2u, "One", "x1.0" },
                                                                                     { 3u, "OneAndAHalf", "x1.5" } },
                                uint32_t{ 2 });
        general.add_option_change_callback(theme::scale_option, [](ConfigValueVariant now, ConfigValueVariant, OptionChangeContext) {
            constexpr std::array<float, 4> scales{ 0.5F, 0.75F, 1.0F, 1.5F };
            recompui::set_menu_scale(scales.at(std::min<size_t>(std::get<uint32_t>(now), scales.size() - 1)));
        });
        general.add_bool_option(theme::gradients_option, "Gradients", "The menu's panels shade darker toward their bottom.", true);
        general.add_option_change_callback(theme::gradients_option, [](ConfigValueVariant now, ConfigValueVariant, OptionChangeContext) {
            a2ae_lua::theme::set_gradients(std::get<bool>(now));
        });
        general.add_bool_option(theme::centered_option, "Center Menu", "The menu over the game stands in the middle of the screen, not at its left.", false);
        general.add_option_change_callback(theme::centered_option, [](ConfigValueVariant now, ConfigValueVariant, OptionChangeContext) {
            a2ae_lua::theme::set_centered(std::get<bool>(now));
        });
        general.add_bool_option(theme::popups_off_option, "Disable Popups", "No popups at the upper right of who joined, left, died or went where.");
        general.add_option_change_callback(theme::popups_off_option, [](ConfigValueVariant now, ConfigValueVariant, OptionChangeContext) {
            a2ae_lua::theme::set_popups_off(std::get<bool>(now));
        });
        // The free camera (src/game/camera_hooks.cpp), which the menu has under Options, Camera.
        general.add_bool_option(camera_option, "Free Camera",
                                "The right stick turns the view around Mario, freely, where the game would turn it its own way. "
                                "Cutscenes, dialogs, C-up and rooms with a fixed camera still have the game's. While it turns the view, "
                                "the right stick does not press the C buttons (the keyboard's arrows still do).",
                                false);
        general.add_bool_option(camera_mouse_option, "Mouse Look",
                                "The mouse turns the free camera too, the cursor held in the window while it does. Opening the menu lets it go.",
                                false);
        general.add_number_option(camera_speed_x_option, "Turning Speed", "How fast the stick turns the view around.", 10, 200, 10, 0, true, 100);
        general.add_number_option(camera_speed_y_option, "Tilting Speed", "How fast the stick tilts the view up and down.", 10, 200, 10, 0, true, 100);
        general.add_bool_option(camera_invert_x_option, "Invert Turning", "The stick turns the view the other way round.", false);
        general.add_bool_option(camera_invert_y_option, "Invert Tilting", "The stick tilts the view the other way round.", false);
        general.add_bool_option(camera_l_option, "L Centering", "Holding L turns the view behind Mario.", false);
        general.add_bool_option(camera_dpad_option, "D-Pad Turning",
                                "Left and Right on the D-pad turn the view an eighth of the way round, Up straightens it to the nearest "
                                "eighth, and Down stops the stick and the mouse turning it, until Down again.",
                                false);
        general.add_bool_option(camera_collision_option, "Collision",
                                "The view keeps out of walls, the ground and ceilings. Off, it goes through them, which shows what is "
                                "behind.",
                                true);
        for (size_t at = 0; at < stick_options.size(); at++) {
            const bool left = at < 3;
            const char* what = at % 3 == 0 ? "Rotate" : at % 3 == 1 ? "Invert Across" : "Invert Up and Down";
            const std::string about = at % 3 == 0 ? "The stick reads a quarter turned: pushed up, it reads as pushed right, as for a controller held sideways."
                                    : at % 3 == 1 ? "The stick reads left for right, and right for left."
                                                  : "The stick reads up for down, and down for up.";
            general.add_bool_option(stick_options.at(at), std::string{ left ? "Left Stick: " : "Right Stick: " } + what, about, false);
            general.add_option_change_callback(stick_options.at(at), [](ConfigValueVariant, ConfigValueVariant, OptionChangeContext) { tell_sticks(); });
        }
        general.add_bool_option(gamepads_off_option, "Disable Gamepads",
                                "The game reads no controller, only the keyboard. The menu still takes a controller.", false);
        general.add_option_change_callback(gamepads_off_option, [](ConfigValueVariant now, ConfigValueVariant, OptionChangeContext) {
            recompinput::set_gamepads_disabled(std::get<bool>(now));
        });
        for (const char* option : camera_options) {
            general.add_option_change_callback(option, [](ConfigValueVariant, ConfigValueVariant, OptionChangeContext) { tell_camera(); });
        }
        for (const a2ae_lua::risky::Setting& risk : a2ae_lua::risky::settings) {
            general.add_bool_option(risk.warned, risk.warned, "Whether the player was warned of it.", false, true);
        }
    }
#endif
}

void sm64::init_config() {
    std::filesystem::path app_dir = recompui::file::get_app_folder_path();
    if (!app_dir.empty()) {
        std::filesystem::create_directories(app_dir);
    }

    recompui::config::GeneralTabOptions general_options{};
    // Rumble has nothing to drive but in the load-time program: A2AE has no rumble code (no osMotor call). Nothing reads the gyro's
    // or the mouse's movement (RecompFrontend's get_gyro_deltas and get_mouse_deltas are called by no one). A Mouse
    // Sensitivity above 0 would even capture the cursor while the game runs, for nothing.
#ifdef A2AE_LIVE
    // The load-time program rumbles by hooks of its own (src/game/rumble_hooks.cpp).
    general_options.has_rumble_strength = true;
#else
    general_options.has_rumble_strength = false;
#endif
    general_options.has_gyro_sensitivity = false;
    general_options.has_mouse_sensitivity = false;
    recomp::config::Config& general = recompui::config::create_general_tab(general_options);
    add_pad_options(general);
#ifdef A2AE_LIVE
    add_menu_options(general);
#else
    (void)general;
#endif
    recompui::config::create_controls_tab();

    recomp::config::Config& graphics = recompui::config::create_graphics_tab();
#ifndef A2AE_LIVE
    // HUD Placement only tells RT64 how far out to put rectangles the game aligns to an edge with RT64's extended
    // display list commands, which the game's own code issues none of; the load-time program's hooks put the HUD's
    // there (src/game/view_hooks.cpp), and the other builds have them not. RecompFrontend always adds it; hidden, it
    // stays in graphics.json and on RT64 as it was.
    graphics.update_option_hidden(recompui::config::graphics::options::hr_option, true);
#endif
    sm64::init_hires_font();
    graphics.add_bool_option(a2ae_lua::theme::show_fps_option, "Show FPS",
                             "The game's frames a second at the screen's lower left: its own, not the frames the Framerate "
                             "setting draws between them.",
                             false);
    graphics.add_option_change_callback(a2ae_lua::theme::show_fps_option,
        [](recomp::config::ConfigValueVariant now, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            a2ae_lua::theme::set_shows_fps(std::get<bool>(now));
        });
    graphics.add_bool_option(a2ae_lua::theme::show_ping_option, "Show Ping",
                             "In a session, your round trip to the server at the screen's lower left, in milliseconds.", false);
    graphics.add_option_change_callback(a2ae_lua::theme::show_ping_option,
        [](recomp::config::ConfigValueVariant now, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            a2ae_lua::theme::set_shows_ping(std::get<bool>(now));
        });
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
    // Both by the load-time program's own hooks (src/game/view_hooks.cpp), which the other builds have not.
    graphics.add_enum_option(
        detail_option,
        "Level of Detail",
        "How far away each model is drawn in its detailed version, where it has more than one."
        "<br/>"
        "<b>Original:</b> as on the console. <b>High:</b> four times as far. <b>Highest:</b> always. "
        "Models a level hides when far away are seen from farther too. Only drawing changes, never what the game does.",
        detail_options,
        sm64::Detail::Original
    );
    graphics.add_option_change_callback(detail_option,
        [](recomp::config::ConfigValueVariant cur_value, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            sm64::set_detail(static_cast<sm64::Detail>(std::get<uint32_t>(cur_value)));
        });
    // Expand is the option's default, which a first start, with no graphics.json, is told by no callback.
    sm64::set_aspect_expanded(true);
    // Under Expand objects at the sides are culled to the window's width, not the game's 4:3, so that they do not
    // appear late there.
    graphics.add_option_change_callback(recompui::config::graphics::options::ar_option,
        [](recomp::config::ConfigValueVariant cur_value, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            sm64::set_aspect_expanded(static_cast<ultramodern::renderer::AspectRatio>(std::get<uint32_t>(cur_value)) ==
                                      ultramodern::renderer::AspectRatio::Expand);
        });
#endif

    recomp::config::Config& sound = recompui::config::create_sound_tab();
#ifdef A2AE_LIVE
    // By the load-time program's hook on the game's sound (src/game/sound_hooks.cpp).
    for (const char* volume : { music_volume_option, effects_volume_option }) {
        const bool music = volume == music_volume_option;
        sound.add_number_option(volume, music ? "Music Volume" : "Sound Effects Volume",
                                music ? "The music and the jingles, of the main volume." : "Everything else the game sounds, of the main volume.",
                                0, 100, 1, 0, true, 100);
        sound.add_option_change_callback(volume,
            [](recomp::config::ConfigValueVariant, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
                recomp::config::Config& now = recompui::config::get_sound_config();
                sm64::set_sound_gains(static_cast<float>(std::get<double>(now.get_option_value(music_volume_option)) / 100),
                                      static_cast<float>(std::get<double>(now.get_option_value(effects_volume_option)) / 100));
            });
    }
#endif
#ifdef A2AE_LIVE
    sound.add_enum_option(sound_output_option, "Sound Output",
                          "As the game's own sound options have it: Original keeps the one the save file has.",
                          std::vector<recomp::config::ConfigOptionEnumOption>{ { 0, "Original", "Original" },
                                                                               { 1, "Stereo", "Stereo" },
                                                                               { 2, "Mono", "Mono" },
                                                                               { 3, "Headset", "Headset" } },
                          uint32_t{ 0 });
    sound.add_option_change_callback(sound_output_option,
        [](recomp::config::ConfigValueVariant now, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            sm64::set_sound_output(std::get<uint32_t>(now));
        });
#endif
    sound.add_bool_option(mute_option, "Mute in Background", "No sound while the game's window is not in front.", false);
    sound.add_option_change_callback(mute_option,
        [](recomp::config::ConfigValueVariant cur_value, recomp::config::ConfigValueVariant, recomp::config::OptionChangeContext) {
            sm64::set_mute_in_background(std::get<bool>(cur_value));
        });
    recompui::config::create_mods_tab();

    // Framerate starts at Original (its safe value in src/lua/risky_settings.h too), the game's own 30 frames a second, where RecompFrontend's default is Display:
    // drawing frames between the game's needs the scene tagged for RT64's interpolation, which the game's own code
    // does not do, so between frames Mario's parts, the sky's wrap and snow may jump. A
    // player may still choose Display or Manual. RecompFrontend's default can only be set where it adds the option,
    // so it is set here instead, on a first start alone: with no graphics.json (nor its backup), loading saves the
    // defaults, and this saves Original over them below, which applies it to the renderer (the tab's save callback).
    // Afterwards the saved file is the player's choice.
    const auto never_saved = [](const std::string& id) {
        const std::filesystem::path file = recomp::get_config_path() / (id + ".json");
        return !std::filesystem::exists(file) && !recomp::open_input_backup_file(file).good();
    };
    const bool first_start = never_saved(recompui::config::graphics::id);
    const bool general_new = never_saved(recompui::config::general::id);
    const bool sound_new = never_saved(recompui::config::sound::id);

    recompui::config::finalize();

    // A tab with no file yet is saved with its defaults, but the options' change callbacks are not called as they are
    // when a file is read, so what they set up (the free camera, the sticks, the menu's look, the volume) would keep
    // the program's own starting values until the next start. Reading the file just saved calls them.
    // Each tab is asked for again: `graphics` above is an element of RecompFrontend's vector of tabs, which adding the
    // Sound and Mods tabs may have moved, so it may point at freed memory now.
    if (general_new) {
        recompui::config::get_general_config().load_config();
    }
    if (sound_new) {
        recompui::config::get_sound_config().load_config();
    }
    if (first_start) {
        recomp::config::Config& loaded_graphics = recompui::config::get_graphics_config();
        loaded_graphics.load_config();
        loaded_graphics.set_option_value(recompui::config::graphics::options::rr_option,
            static_cast<uint32_t>(ultramodern::renderer::RefreshRate::Original));
        loaded_graphics.save_config();
    }
}
