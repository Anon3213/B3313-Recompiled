// Rumble, which B3313 has none of (it never reaches a Rumble Pak), written for this program: once a game frame, at
// update_camera's return (a hook of the load-time program, live_recomp.cpp's program hooks), the game's own Mario is
// compared with how he was the frame before, and an explosion near him is seen at bhv_explosion_init's entry. Each
// asks the pad to rumble for a number of the console's retraces, the longest asking winning; RecompFrontend drives the
// pad at the Controls' Rumble Strength, the pad's high motor only, so an event's strength is how long it lasts. The
// count goes down at each retrace (`sm64::rumble_retrace`), so a pause, a warp or a game that stops cannot leave the
// motor on. Only this game's Mario is read, so another player's falls never rumble this pad; nothing is written.

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>

#include "recomp.h"
#include "recompinput/recompinput.h"

#include "sm64.h"
#include "sm64_variables.h"

namespace {
    using sm64::game_address;
    namespace variables = sm64::variables;

    constexpr int32_t mario = game_address(variables::mario_states); // gMarioStates[0]
    constexpr int32_t current_object = game_address(variables::current_object);
    constexpr int32_t curr_level = game_address(variables::curr_level);
    constexpr int32_t curr_area = game_address(variables::curr_area_index);

    // struct MarioState: what Mario does, and how much harm is still to come off his health.
    constexpr int32_t mario_action = 0x0C;
    constexpr int32_t mario_position = 0x3C; // f32 x, y, z
    constexpr int32_t mario_fall_speed = 0x4C; // vel[1], f32
    constexpr int32_t mario_hurt = 0xB2;     // hurtCounter, u8
    constexpr int32_t object_position = 0xA0; // oPosX, oPosY, oPosZ

    constexpr uint32_t air_flag = 0x800; // ACT_FLAG_AIR
    constexpr uint32_t action_group = 0x1C0;   // ACT_GROUP_MASK
    constexpr uint32_t group_submerged = 0xC0; // a landing in water is no hard one
    constexpr uint32_t ground_pound_land = 0x0080023C;
    constexpr uint32_t grand_star = 0x1909;
    constexpr std::array<uint32_t, 4> star_grabs{ 0x1302, 0x1303, 0x1307, 0x1904 };

    // How long each rumbles, in retraces (60 a second).
    constexpr int hurt_retraces = 10;
    constexpr int ground_pound_retraces = 12;
    constexpr int landing_retraces = 6;
    constexpr int star_retraces = 18;
    constexpr int grand_star_retraces = 24;
    constexpr int explosion_retraces = 16;
    constexpr float explosion_reach = 1500;
    constexpr float hard_landing_speed = -50;

    std::atomic<int> retraces_left = 0;

    struct Seen {
        uint32_t action = 0;
        uint8_t hurt = 0;
        float fall_speed = 0;
        int32_t place = -1;
    } last;

    // A2AE_RUMBLE_LOG: each asking, for a test with no pad to feel it.
    const bool logs = std::getenv("A2AE_RUMBLE_LOG") != nullptr;

    void ask(int retraces) {
        if (logs) {
            std::printf("rumble: %d retraces\n", retraces);
            std::fflush(stdout);
        }
        int now = retraces_left.load();
        while (now < retraces && !retraces_left.compare_exchange_weak(now, retraces)) {
        }
    }

    float read_float(const uint8_t* rdram, int32_t address) {
        return std::bit_cast<float>(MEM_W(0, address));
    }

    int32_t place_of(const uint8_t* rdram) {
        return static_cast<int16_t>(MEM_H(0, curr_level)) * 256 + static_cast<int16_t>(MEM_H(0, curr_area));
    }
} // namespace

void sm64::rumble_retrace() {
    recompinput::update_rumble();
    int left = retraces_left.load();
    // Down by one, unless the game's thread asked for more meanwhile, which then stands.
    while (left > 0 && !retraces_left.compare_exchange_weak(left, left - 1)) {
    }
    recompinput::set_rumble(0, left > 0);
}

// At update_camera's return (from the free camera's hook there, camera_hooks.cpp): once a game frame, after Mario has
// moved.
extern "C" void a2ae_rumble_frame(uint8_t* rdram, recomp_context*) {
    const Seen now{ static_cast<uint32_t>(MEM_W(mario_action, mario)), static_cast<uint8_t>(MEM_BU(mario_hurt, mario)),
                    read_float(rdram, mario + mario_fall_speed), place_of(rdram) };
    // Another level or area, or a Mario made anew there: what he was before says nothing.
    if (now.place == last.place) {
        if (now.hurt > last.hurt) {
            ask(hurt_retraces);
        }
        if (now.action != last.action) {
            if (now.action == ground_pound_land) {
                ask(ground_pound_retraces);
            } else if (now.action == grand_star) {
                ask(grand_star_retraces);
            } else if (std::find(star_grabs.begin(), star_grabs.end(), now.action) != star_grabs.end()) {
                ask(star_retraces);
            } else if ((last.action & air_flag) != 0 && (now.action & air_flag) == 0 && (now.action & action_group) != group_submerged &&
                       last.fall_speed < hard_landing_speed) {
                ask(landing_retraces);
            }
        }
    }
    last = now;
}

// At bhv_explosion_init's entry, the object being the explosion: the nearer to Mario, the longer.
extern "C" void a2ae_rumble_explosion(uint8_t* rdram, recomp_context*) {
    const int32_t object = MEM_W(0, current_object);
    if (object == 0) {
        return;
    }
    float distance = 0;
    for (int32_t axis = 0; axis < 3; axis++) {
        const float apart = read_float(rdram, object + object_position + axis * 4) - read_float(rdram, mario + mario_position + axis * 4);
        distance += apart * apart;
    }
    distance = std::sqrt(distance);
    if (distance < explosion_reach) {
        ask(static_cast<int>(static_cast<float>(explosion_retraces) * (1 - distance / explosion_reach)) + 2);
    }
}
