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
#include <cstdlib>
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

    std::atomic<bool> enabled = false;
    std::atomic<float> speed_x = 1;
    std::atomic<float> speed_y = 1;
    std::atomic<bool> invert_x = false;
    std::atomic<bool> invert_y = false;
    std::atomic<bool> mouse_look = false;
    constexpr float mouse_turn = 0.004F; // radians a pixel the mouse moves, at speed 1

    constexpr int32_t lakitu = game_address(variables::lakitu_state);
    constexpr int32_t lakitu_focus = 0x80; // Vec3f, where the view looks, as drawn
    constexpr int32_t lakitu_pos = 0x8C;   // Vec3f, where it looks from
    constexpr int32_t mario_pos = game_address(variables::mario_states) + 0x3C;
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
    constexpr float wall_radius = 50;
    constexpr float over_ground = 60;   // the eye keeps this over the ground under it
    constexpr float ground_looked_from = 150; // the ground under a point is looked for from this far over it
    constexpr float march_step = 50;

    constexpr float above_mario = 120;
    constexpr float distance = 1000;
    constexpr float pitch_least = -0.1F;
    constexpr float nearest = 40;       // the eye from the focus at least, so that the view has a way it looks
    constexpr float pitch_most = 1.3F;
    constexpr float turn_per_frame = 0.06F; // radians, the stick held over at speed 1
    constexpr float focus_follows = 0.35F;  // of the way to Mario, each frame

    struct Free {
        bool active = false;
        float yaw = 0;   // radians, from the focus to the eye, 0 along +Z
        float pitch = 0; // radians, the eye above the focus
        std::array<float, 3> focus{};
        int16_t yaw_written = 0;
    } view;

    int32_t camera = 0; // the Camera update_camera was given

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

    // The height of the ground under `point`, looked for from a little over it: a hill the point is in is found so.
    float ground_under(uint8_t* rdram, recomp_context* ctx, const recomp_context& saved, const std::array<float, 3>& point) {
        *ctx = saved;
        // Two floats first, in $f12 and $f14 (as the Lua layer's calls of the game put them); the third in $a2 and the
        // Surface** in $a3.
        ctx->f12.u32l = std::bit_cast<uint32_t>(point[0]);
        ctx->f14.u32l = std::bit_cast<uint32_t>(point[1] + ground_looked_from);
        ctx->r6 = static_cast<gpr>(std::bit_cast<int32_t>(point[2]));
        ctx->r7 = static_cast<gpr>(scratch + 0x10);
        call_game(rdram, ctx, saved, floor_finder);
        return ctx->f0.fl;
    }

    // Moves `to` from `from` as far as the level lets it: no farther than a step before a wall, or before the ground
    // rises to within `over_ground` of the line, as a hill between Mario and the eye does.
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
            if (in_a_wall(rdram, ctx, saved, point) || point[1] < ground_under(rdram, ctx, saved, point) + over_ground) {
                break;
            }
            reached = point;
        }
        MEM_H(0, camera_collision) = collision_before;
        *ctx = saved;
        return reached;
    }
} // namespace

void sm64::set_free_camera(bool on, bool mouse, float speed_across, float speed_up, bool invert_across, bool invert_up) {
    enabled.store(on);
    mouse_look.store(on && mouse);
    if (!on || !mouse) {
        recompinput::set_mouse_look(false);
    }
    if (!on) {
        recompinput::set_right_analog_suppressed(false); // at once: the pause screen runs no update_camera
    }
    speed_x.store(speed_across);
    speed_y.store(speed_up);
    invert_x.store(invert_across);
    invert_y.store(invert_up);
}

// At update_camera's entry: the Camera, and a turn the game gave it meanwhile (an instant warp turns it), followed.
extern "C" void a2ae_camera_begin(uint8_t* rdram, recomp_context* ctx) {
    camera = static_cast<int32_t>(ctx->r4);
    if (view.active && camera != 0) {
        const auto now = static_cast<int16_t>(MEM_H(camera_yaw, camera));
        if (now != view.yaw_written) {
            view.yaw += static_cast<float>(static_cast<int16_t>(now - view.yaw_written)) * std::numbers::pi_v<float> / 32768.0F;
        }
    }
}

// At update_camera's return, which rumble's frame shares (rumble_hooks.cpp): the view turned by the stick, around a
// point over Mario, kept out of walls and the ground.
extern "C" void a2ae_camera_end(uint8_t* rdram, recomp_context* ctx) {
    a2ae_rumble_frame(rdram, ctx);
    const bool yielding = yields(rdram);
    recompinput::set_right_analog_suppressed(!yielding);
    recompinput::set_mouse_look(!yielding && mouse_look.load()); // the cursor is the player's while the game has the view
    if (yielding) {
        view.active = false;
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
    if (mouse_look.load()) {
        float across = 0;
        float up = 0;
        recompinput::get_mouse_look_deltas(&across, &up);
        x += across * mouse_turn / turn_per_frame;
        y -= up * mouse_turn / turn_per_frame;
    }
    view.yaw += x * turn_per_frame * speed_x.load() * (invert_x.load() ? -1.0F : 1.0F);
    view.pitch = std::clamp(view.pitch + y * turn_per_frame * speed_y.load() * (invert_y.load() ? -1.0F : 1.0F), pitch_least, pitch_most);
    std::array<float, 3> mario = read_vector(rdram, mario_pos);
    mario[1] += above_mario;
    for (size_t axis = 0; axis < 3; axis++) {
        view.focus.at(axis) += (mario.at(axis) - view.focus.at(axis)) * focus_follows;
    }
    const float across = std::cos(view.pitch) * distance;
    const std::array<float, 3> wanted{ view.focus[0] + std::sin(view.yaw) * across, view.focus[1] + std::sin(view.pitch) * distance,
                                       view.focus[2] + std::cos(view.yaw) * across };
    std::array<float, 3> eye = as_far_as_level(rdram, ctx, view.focus, wanted);
    if (const float reached = std::hypot(eye[0] - view.focus[0], eye[1] - view.focus[1], eye[2] - view.focus[2]); reached < nearest) {
        for (size_t axis = 0; axis < 3; axis++) {
            eye.at(axis) = view.focus.at(axis) + (wanted.at(axis) - view.focus.at(axis)) * nearest / distance;
        }
    }
    write_vector(rdram, lakitu + lakitu_focus, view.focus);
    write_vector(rdram, lakitu + lakitu_pos, eye);
    // The camera's yaw, from the focus to the eye as the game's calculate_yaw has it, which Mario's stick goes by: the
    // eye is on that line however near the walls let it be.
    view.yaw_written = game_angle(view.yaw);
    MEM_H(camera_yaw, camera) = view.yaw_written;
    MEM_H(camera_next_yaw, camera) = view.yaw_written;
}
