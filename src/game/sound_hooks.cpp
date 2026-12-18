// Music and sound effects at volumes of their own, by a hook of the load-time program (live_recomp.cpp's program hooks)
// at reclaim_notes's entry, which the game's sound runs each tick after every sequence player has worked out how loud
// each of its notes is to be, and before the notes are made. Each loudness is scaled there: it is worked out anew from
// the channel's and the player's volumes each tick, so the game's own fades, its music lowered under a dialog and its
// pause go on as they are, in proportion, and nothing is scaled twice. Only the sound changes, which nothing the game
// plays by reads (research/camera-sound-rumble-feasibility.md in the workshop says how this was found).

#include <array>
#include <atomic>
#include <bit>
#include <cstdint>

#include "recomp.h"

#include "sm64.h"

namespace {
    using sm64::game_address;

    std::atomic<float> music_gain = 1;
    std::atomic<float> effects_gain = 1;

    // gSequencePlayers: three of 0x140 bytes, the level's music (0), the jingles and second music (1), the sound
    // effects (2). A player, a channel and a layer each say whether they are on in the top bit of their first word.
    constexpr int32_t sequence_players = game_address(0x80222618);
    constexpr int32_t player_size = 0x140;
    constexpr int32_t player_channels = 0x2C;
    constexpr int32_t channel_layers = 0x44;
    constexpr int32_t layer_note = 0x44;
    constexpr int32_t layer_velocity = 0x2C; // f32: how loud its note is
    constexpr int32_t no_channel = game_address(0x80225BD8); // a player's channel that is none
    constexpr size_t players = 3;
    constexpr size_t effects_player = 2;
    constexpr int32_t channels = 16;
    constexpr int32_t layers = 4;

    bool is_on(const uint8_t* rdram, int32_t address) {
        return (static_cast<uint32_t>(MEM_W(0, address)) & 0x80000000U) != 0;
    }
} // namespace

void sm64::set_sound_gains(float music, float effects) {
    music_gain.store(music);
    effects_gain.store(effects);
}

extern "C" void a2ae_sound_gains(uint8_t* rdram, recomp_context*) {
    const std::array<float, players> gains{ music_gain.load(), music_gain.load(), effects_gain.load() };
    if (gains[0] == 1 && gains[effects_player] == 1) {
        return;
    }
    for (size_t which = 0; which < players; which++) {
        const int32_t player = sequence_players + static_cast<int32_t>(which) * player_size;
        if (!is_on(rdram, player) || gains.at(which) == 1) {
            continue;
        }
        for (int32_t channel_at = 0; channel_at < channels; channel_at++) {
            const int32_t channel = MEM_W(player_channels + channel_at * 4, player);
            if (channel == no_channel || channel == 0 || !is_on(rdram, channel)) {
                continue;
            }
            for (int32_t layer_at = 0; layer_at < layers; layer_at++) {
                const int32_t layer = MEM_W(channel_layers + layer_at * 4, channel);
                if (layer == 0 || !is_on(rdram, layer) || MEM_W(layer_note, layer) == 0) {
                    continue;
                }
                const float loud = std::bit_cast<float>(MEM_W(layer_velocity, layer));
                MEM_W(layer_velocity, layer) = std::bit_cast<int32_t>(loud * gains.at(which));
            }
        }
    }
}
