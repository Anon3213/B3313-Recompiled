// The free camera, off unless the player turns it on (Options, Camera): turned by the right stick around Mario, by hooks
// of the load-time program (live_recomp.cpp's program hooks) on update_camera, which is mostly the US game's own code
// (research/camera-sound-rumble-feasibility.md in the workshop says how that was found, in all three versions).
//
// The game's camera runs as it would, every frame: at update_camera's return this one only writes where the view is
// drawn from (gLakituState's focus and pos, which the game makes anew from its own state each frame) and the camera's
// yaw, which Mario's stick is turned by. So it can give way to the game's camera at any moment, and does: in a
// cutscene, a dialog, C-up's look and the cannon, and in the modes a room fixes the camera in. The eye is kept out of walls
// and the ground by the game's own checks, marched from the focus. Turned off, nothing is
// written. Nothing of this is sent: other players' games never see it.
//
// While it turns the view the right stick is kept from the C buttons it is bound to (RecompFrontend's
// set_right_analog_suppressed); the keyboard's arrows still press them. With Mouse Look the mouse turns it too, the
// cursor held while it does (set_mouse_look, a change of this program's to RecompFrontend) and free again whenever the
// game has the view or a menu is open.

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <numbers>

#include "recomp.h"
#include "recompinput/recompinput.h"

#include "sm64.h"
#include "sm64_variables.h"

extern "C" recomp_func_t* get_function(int32_t addr);
extern "C" void a2ae_rumble_frame(uint8_t* rdram, recomp_context* ctx);

namespace {
    using sm64::game_address;
    namespace variables = sm64::variables;

    // The settings, set by the menu's thread and read once a frame by the game's.
    std::mutex settings_lock;
    sm64::FreeCamera settings_set;
    std::atomic<bool> enabled = false; // read where the whole settings are not needed
    constexpr float mouse_turn = 0.004F; // radians a pixel the mouse moves, at speed 1

    sm64::FreeCamera settings() {
        const std::lock_guard<std::mutex> held{ settings_lock };
        return settings_set;
    }

    constexpr int32_t lakitu = game_address(variables::lakitu_state);
    constexpr int32_t lakitu_focus = 0x80; // Vec3f, where the view looks, as drawn
    constexpr int32_t lakitu_pos = 0x8C;   // Vec3f, where it looks from
    constexpr int32_t mario_pos = game_address(variables::mario_states) + 0x3C;
    constexpr int32_t mario_facing = game_address(variables::mario_states) + 0x2E; // s16, faceAngle's yaw
    // gControllers[0]: the buttons held, and those pressed this frame.
    constexpr int32_t buttons_down = game_address(variables::controllers) + 0x10;
    constexpr int32_t buttons_pressed = game_address(variables::controllers) + 0x12;
    constexpr uint16_t button_l = 0x0020;
    constexpr uint16_t dpad_up = 0x0800;
    constexpr uint16_t dpad_down = 0x0400;
    constexpr uint16_t dpad_left = 0x0200;
    constexpr uint16_t dpad_right = 0x0100;
    constexpr float eighth = std::numbers::pi_v<float> / 4;
    constexpr float centering_most = std::numbers::pi_v<float> / 16; // radians a frame that holding L turns at most
    constexpr int32_t dialog_id = game_address(variables::dialog_id);
    constexpr int32_t camera_collision = game_address(0x80361180); // s16: walls flagged as no-camera are passed

    // struct Camera.
    constexpr int32_t camera_mode = 0x00;     // u8
    constexpr int32_t camera_yaw = 0x02;      // s16: the way the view looks, Mario's stick turned by it
    constexpr int32_t camera_cutscene = 0x30; // u8: 0 for none
    constexpr int32_t camera_next_yaw = 0x3A; // s16

    // The modes it is free in (the decompilation's numbers): the usual ones. Not C-up (6), the cannon (10), a fixed room
    // (13), spiral stairs (17), parallel tracking (12) or a boss's (11), which a room's author chose for it.
    constexpr std::array<uint8_t, 8> free_modes{ 1, 2, 3, 4, 8, 9, 14, 16 };

    constexpr int32_t wall_collision = game_address(0x80380DE8); // f32_find_wall_collision(x*, y*, z*, offsetY, radius)
    constexpr int32_t scratch = game_address(0x80F00100);        // past the game's 8 MB: the place a wall check moves
    constexpr int32_t floor_finder = game_address(0x80381900); // find_floor(x, y, z, Surface**), the floor's height
    constexpr int32_t ceiling_finder = game_address(0x80381264); // find_ceil(x, y, z, Surface**), the ceiling's
    constexpr float wall_radius = 50;
    constexpr float over_ground = 60;   // the eye keeps this over the ground under it
    // The ground under a point is looked for from this far over it, and the ceiling over it from this far under: a slope
    // or a ceiling the line has just gone into is found so, and a bridge or a floor above it is not.
    constexpr float surface_looked_from = 80;
    constexpr float under_ceiling = 60;
    constexpr float march_step = 50;
    constexpr float walls_looked_after = 2 * wall_radius; // from the focus: walls nearer are those Mario is by
    constexpr float near_enough = 300;  // an eye nearer than this looks for a way from higher up
    constexpr float higher_by = 0.25F;  // radians, each try
    // Hemmed in still, nearer than this, the game's own camera has the view, until there is room again past the second:
    // an eye squeezed in front of Mario shows him from inside.
    constexpr float cramped_under = 200;
    constexpr float roomy_over = 320;

    constexpr float above_mario = 120;
    constexpr float distance = 1000;
    constexpr float pitch_least = -0.1F;
    constexpr float nearest = 5;        // the eye from the focus at least, so that the view has a way it looks
    constexpr float pitch_most = 1.3F;
    constexpr float turn_per_frame = 0.06F; // radians, the stick held over at speed 1
    constexpr float focus_follows = 0.35F;  // of the way to Mario, each frame

    struct Free {
        bool active = false;
        float yaw = 0;   // radians, from the focus to the eye, 0 along +Z
        float pitch = 0; // radians, the eye above the focus
        std::array<float, 3> focus{};
        int16_t yaw_written = 0;
        bool cramped = false; // the game's camera has the view for want of room
        bool locked = false;  // the D-pad's Down: the stick and the mouse turn it no more, until Down again
    } view;

    // `angle` brought within half a turn either side of 0.
    float wrapped(float angle) {
        return std::remainder(angle, 2 * std::numbers::pi_v<float>);
    }

    int32_t camera = 0; // the Camera update_camera was given
    // The game's frames since update_camera last returned: on a screen that runs none (the pause screen, the file
    // select) the stick and the cursor are the player's again.
    std::atomic<int> frames_without_camera = 0;
    constexpr int camera_gone_after = 2;

    float read_float(const uint8_t* rdram, int32_t address) {
        return std::bit_cast<float>(MEM_W(0, address));
    }

    void write_float(uint8_t* rdram, int32_t address, float value) {
        MEM_W(0, address) = std::bit_cast<int32_t>(value);
    }

    std::array<float, 3> read_vector(const uint8_t* rdram, int32_t address) {
        return { read_float(rdram, address), read_float(rdram, address + 4), read_float(rdram, address + 8) };
    }

    void write_vector(uint8_t* rdram, int32_t address, const std::array<float, 3>& vector) {
        for (int32_t at = 0; at < 3; at++) {
            write_float(rdram, address + at * 4, vector.at(static_cast<size_t>(at)));
        }
    }

    int16_t game_angle(float radians) {
        return static_cast<int16_t>(std::lround(radians * 32768.0F / std::numbers::pi_v<float>));
    }

    // Whether the game's camera is to have the view: off, or a moment the game frames itself.
    bool yields(const uint8_t* rdram) {
        if (!enabled.load() || camera == 0 || MEM_BU(camera_cutscene, camera) != 0 || static_cast<int16_t>(MEM_H(0, dialog_id)) != -1) {
            return true;
        }
        const auto mode = static_cast<uint8_t>(MEM_BU(camera_mode, camera));
        return std::find(free_modes.begin(), free_modes.end(), mode) == free_modes.end();
    }

    // The view as the game's camera has it, taken up where this one begins.
    void take_up(const uint8_t* rdram) {
        const std::array<float, 3> focus = read_vector(rdram, lakitu + lakitu_focus);
        const std::array<float, 3> eye = read_vector(rdram, lakitu + lakitu_pos);
        const float dx = eye[0] - focus[0];
        const float dy = eye[1] - focus[1];
        const float dz = eye[2] - focus[2];
        view.yaw = std::atan2(dx, dz);
        view.pitch = std::clamp(std::atan2(dy, std::hypot(dx, dz)), pitch_least, pitch_most);
        view.focus = focus;
        view.active = true;
        if (camera != 0) {
            view.yaw_written = static_cast<int16_t>(MEM_H(camera_yaw, camera)); // what the game has, so nothing is added twice
        }
    }

    // Calls the game's function at `address` from a hook, as the game would, on a stack frame below the hook's.
    void call_game(uint8_t* rdram, recomp_context* ctx, const recomp_context& saved, int32_t address) {
        ctx->r29 = static_cast<gpr>(static_cast<int32_t>((static_cast<uint32_t>(saved.r29) - 0x100) & ~7U));
        get_function(address)(rdram, ctx);
    }

    // Whether the game's own wall check pushes `point` out of a wall.
    bool in_a_wall(uint8_t* rdram, recomp_context* ctx, const recomp_context& saved, const std::array<float, 3>& point) {
        write_vector(rdram, scratch, point);
        *ctx = saved;
        ctx->r4 = static_cast<gpr>(scratch);
        ctx->r5 = static_cast<gpr>(scratch + 4);
        ctx->r6 = static_cast<gpr>(scratch + 8);
        ctx->r7 = static_cast<gpr>(std::bit_cast<int32_t>(0.0F)); // offsetY
        MEM_W(0x10, static_cast<int32_t>((static_cast<uint32_t>(saved.r29) - 0x100) & ~7U)) = std::bit_cast<int32_t>(wall_radius);
        call_game(rdram, ctx, saved, wall_collision);
        const std::array<float, 3> pushed = read_vector(rdram, scratch);
        return std::hypot(pushed[0] - point[0], pushed[2] - point[2]) > 1;
    }

    // The height the game's find_floor or find_ceil gives at `point`, looked for from `height`.
    float surface_at(uint8_t* rdram, recomp_context* ctx, const recomp_context& saved, const std::array<float, 3>& point, float height,
                     int32_t finder) {
        *ctx = saved;
        // Two floats first, in $f12 and $f14 (as the Lua layer's calls of the game put them); the third in $a2 and the
        // Surface** in $a3.
        ctx->f12.u32l = std::bit_cast<uint32_t>(point[0]);
        ctx->f14.u32l = std::bit_cast<uint32_t>(height);
        ctx->r6 = static_cast<gpr>(std::bit_cast<int32_t>(point[2]));
        ctx->r7 = static_cast<gpr>(scratch + 0x10);
        call_game(rdram, ctx, saved, finder);
        return ctx->f0.fl;
    }

    // Whether the ground has risen to within `over_ground` of `point`, or a ceiling come down to within `under_ceiling`.
    bool too_near_ground_or_ceiling(uint8_t* rdram, recomp_context* ctx, const recomp_context& saved, const std::array<float, 3>& point) {
        const float ground = surface_at(rdram, ctx, saved, point, point[1] + surface_looked_from, floor_finder);
        if (point[1] < ground + over_ground) {
            return true;
        }
        const float ceiling = surface_at(rdram, ctx, saved, point, point[1] - surface_looked_from, ceiling_finder);
        return point[1] > ceiling - under_ceiling;
    }

    // Moves `to` from `from` as far as the level lets it: no farther than a step before a wall, before the ground rises
    // to within `over_ground` of the line, as a hill between Mario and the eye does, or before a ceiling comes down to
    // within `under_ceiling` of it.
    std::array<float, 3> as_far_as_level(uint8_t* rdram, recomp_context* ctx, const std::array<float, 3>& from, const std::array<float, 3>& to) {
        const float length = std::hypot(to[0] - from[0], to[1] - from[1], to[2] - from[2]);
        const int steps = std::max(1, static_cast<int>(length / march_step));
        const recomp_context saved = *ctx;
        const int16_t collision_before = static_cast<int16_t>(MEM_H(0, camera_collision));
        MEM_H(0, camera_collision) = 1;
        std::array<float, 3> reached = from;
        for (int step = 1; step <= steps; step++) {
            const float share = static_cast<float>(step) / static_cast<float>(steps);
            std::array<float, 3> point{};
            for (size_t axis = 0; axis < 3; axis++) {
                point.at(axis) = from.at(axis) + (to.at(axis) - from.at(axis)) * share;
            }
            // Near the focus the wall check would find the wall Mario stands by, whichever way the line goes from it.
            const bool clear_of_mario = static_cast<float>(step) * march_step > walls_looked_after;
            if ((clear_of_mario && in_a_wall(rdram, ctx, saved, point)) || too_near_ground_or_ceiling(rdram, ctx, saved, point)) {
                break;
            }
            reached = point;
        }
        MEM_H(0, camera_collision) = collision_before;
        *ctx = saved;
        return reached;
    }
} // namespace

void sm64::set_free_camera(const FreeCamera& given) {
    {
        const std::lock_guard<std::mutex> held{ settings_lock };
        settings_set = given;
    }
    enabled.store(given.on);
    if (!given.on || !given.mouse) {
        recompinput::set_mouse_look(false);
    }
    if (!given.on) {
        recompinput::set_right_analog_suppressed(false); // at once: the pause screen runs no update_camera
    }
}

void sm64::camera_frame() {
    if (frames_without_camera.fetch_add(1) + 1 == camera_gone_after) {
        recompinput::set_right_analog_suppressed(false);
        recompinput::set_mouse_look(false);
        view.active = false;
    }
}

namespace {
    // Holding L turns the view behind Mario; the D-pad's Left and Right turn it an eighth of a turn, Up snaps it to the
    // nearest eighth, and Down locks its turning by the stick and the mouse, or frees it. Read from the game's own
    // controller, so a key or button bound to them works too.
    void turn_by_buttons(const uint8_t* rdram, const sm64::FreeCamera& now) {
        const auto down = static_cast<uint16_t>(MEM_HU(0, buttons_down));
        const auto pressed = static_cast<uint16_t>(MEM_HU(0, buttons_pressed));
        if (now.l_centers && (down & button_l) != 0) {
            const float facing = static_cast<float>(static_cast<int16_t>(MEM_H(0, mario_facing))) * std::numbers::pi_v<float> / 32768.0F;
            const float behind = facing + std::numbers::pi_v<float>;
            view.yaw += std::clamp(wrapped(behind - view.yaw), -centering_most, centering_most);
        }
        if (!now.dpad) {
            view.locked = false;
            return;
        }
        const float way = now.invert_across ? -1.0F : 1.0F; // as the stick turns it
        if ((pressed & dpad_left) != 0) {
            view.yaw -= eighth * way;
        }
        if ((pressed & dpad_right) != 0) {
            view.yaw += eighth * way;
        }
        if ((pressed & dpad_up) != 0) {
            view.yaw = std::round(view.yaw / eighth) * eighth;
        }
        if ((pressed & dpad_down) != 0) {
            view.locked = !view.locked;
        }
    }

    // Draws the view from `eye`, and gives the game the yaw from the focus to it, as its calculate_yaw has it, which
    // Mario's stick goes by: the eye is on that line however near the walls let it be.
    void write_view(uint8_t* rdram, const std::array<float, 3>& eye) {
        write_vector(rdram, lakitu + lakitu_focus, view.focus);
        write_vector(rdram, lakitu + lakitu_pos, eye);
        view.yaw = wrapped(view.yaw);
        view.yaw_written = game_angle(view.yaw);
        MEM_H(camera_yaw, camera) = view.yaw_written;
        MEM_H(camera_next_yaw, camera) = view.yaw_written;
    }
} // namespace

// At update_camera's entry: the Camera, and a turn the game gave it meanwhile (an instant warp turns it), followed. A
// Camera other than before, in a level started anew, is taken up afresh.
extern "C" void a2ae_camera_begin(uint8_t* rdram, recomp_context* ctx) {
    if (static_cast<int32_t>(ctx->r4) != camera) {
        view.active = false;
    }
    camera = static_cast<int32_t>(ctx->r4);
    if (view.active && camera != 0) {
        const auto now = static_cast<int16_t>(MEM_H(camera_yaw, camera));
        if (now != view.yaw_written) {
            view.yaw += static_cast<float>(static_cast<int16_t>(now - view.yaw_written)) * std::numbers::pi_v<float> / 32768.0F;
        }
        if (view.cramped) {
            view.yaw_written = now; // the game's camera turns itself while it has the view: each turn followed once
        }
    }
}

// At update_camera's return, which rumble's frame shares (rumble_hooks.cpp): the view turned by the stick, around a
// point over Mario, kept out of walls and the ground.
extern "C" void a2ae_camera_end(uint8_t* rdram, recomp_context* ctx) {
    a2ae_rumble_frame(rdram, ctx);
    frames_without_camera.store(0);
    const sm64::FreeCamera now = settings();
    const bool yielding = yields(rdram);
    const bool mouse_look = now.on && now.mouse;
    recompinput::set_right_analog_suppressed(!yielding);
    recompinput::set_mouse_look(!yielding && mouse_look); // the cursor is the player's while the game has the view
    if (yielding) {
        view.active = false;
        if (!now.on) {
            view.locked = false; // here, on the game's thread, which alone touches the view
        }
        return;
    }
    if (!view.active) {
        take_up(rdram);
    }
    float x = 0;
    float y = 0;
    recompinput::get_right_analog(0, &x, &y);
    // A2AE_CAMERA_TURN: the stick held over by that much, for a test, as an input script has no right stick.
    static const float test_turn = std::getenv("A2AE_CAMERA_TURN") != nullptr ? std::strtof(std::getenv("A2AE_CAMERA_TURN"), nullptr) : 0;
    x += test_turn;
    if (mouse_look) {
        float across = 0;
        float up = 0;
        recompinput::get_mouse_look_deltas(&across, &up);
        x += across * mouse_turn / turn_per_frame;
        y += up * mouse_turn / turn_per_frame; // the mouse moved up looks up, the eye going down
    }
    if (view.locked) {
        x = 0;
    }
    view.yaw += x * turn_per_frame * now.speed_across * (now.invert_across ? -1.0F : 1.0F);
    view.pitch = std::clamp(view.pitch + y * turn_per_frame * now.speed_up * (now.invert_up ? -1.0F : 1.0F), pitch_least, pitch_most);
    turn_by_buttons(rdram, now);
    std::array<float, 3> mario = read_vector(rdram, mario_pos);
    mario[1] += above_mario;
    for (size_t axis = 0; axis < 3; axis++) {
        view.focus.at(axis) += (mario.at(axis) - view.focus.at(axis)) * focus_follows;
    }
    const float across = std::cos(view.pitch) * distance;
    const std::array<float, 3> wanted{ view.focus[0] + std::sin(view.yaw) * across, view.focus[1] + std::sin(view.pitch) * distance,
                                       view.focus[2] + std::cos(view.yaw) * across };
    if (!now.collision) {
        view.cramped = false;
        write_view(rdram, wanted);
        return;
    }
    std::array<float, 3> eye = as_far_as_level(rdram, ctx, view.focus, wanted);
    // Hemmed in, as by a wall behind Mario or a low ceiling: the view from higher up, if that is farther, for this frame
    // alone (the player's tilt stays as they set it).
    const auto reach = [&view_focus = view.focus](const std::array<float, 3>& at) {
        return std::hypot(at[0] - view_focus[0], at[1] - view_focus[1], at[2] - view_focus[2]);
    };
    for (float pitch = view.pitch + higher_by; reach(eye) < near_enough && pitch <= pitch_most; pitch += higher_by) {
        const float wider = std::cos(pitch) * distance;
        const std::array<float, 3> higher{ view.focus[0] + std::sin(view.yaw) * wider, view.focus[1] + std::sin(pitch) * distance,
                                           view.focus[2] + std::cos(view.yaw) * wider };
        if (const std::array<float, 3> tried = as_far_as_level(rdram, ctx, view.focus, higher); reach(tried) > reach(eye)) {
            eye = tried;
        }
    }
    // Blocked at the first step: the eye stays a hair from the focus, on the same line, so that the view still has a way
    // it looks, and nothing is pushed into what blocked it.
    if (const float reached = std::hypot(eye[0] - view.focus[0], eye[1] - view.focus[1], eye[2] - view.focus[2]); reached < nearest) {
        for (size_t axis = 0; axis < 3; axis++) {
            eye.at(axis) = view.focus.at(axis) + (wanted.at(axis) - view.focus.at(axis)) * nearest / distance;
        }
    }
    // A2AE_CAMERA_LOG: every 60 frames with the view, the camera's mode, how far the eye stands from the focus, and its yaw.
    static const bool logs = std::getenv("A2AE_CAMERA_LOG") != nullptr;
    static int logged = 0;
    if (logs && ++logged % 60 == 0) {
        std::printf("free camera: mode %u, eye %.0f from the focus, yaw %.0f degrees, Mario facing %.0f%s\n", static_cast<unsigned>(MEM_BU(camera_mode, camera)),
                    std::hypot(eye[0] - view.focus[0], eye[1] - view.focus[1], eye[2] - view.focus[2]),
                    std::remainder(view.yaw, 2 * std::numbers::pi_v<float>) * 180 / std::numbers::pi_v<float>, static_cast<float>(static_cast<int16_t>(MEM_H(0, mario_facing))) * 180 / 32768.0F, view.locked ? ", locked" : "");
        std::fflush(stdout);
    }
    if (view.cramped ? reach(eye) < roomy_over : reach(eye) < cramped_under) {
        view.cramped = true;
        return; // nothing written: the game's camera, its yaw with it
    }
    if (view.cramped) {
        view.cramped = false;
        take_up(rdram); // from where the game's camera looks, so the view does not jump back
        return;
    }
    write_view(rdram, eye);
}
