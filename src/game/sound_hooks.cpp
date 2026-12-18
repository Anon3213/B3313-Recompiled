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
#include <cstdio>
#include <cstdlib>

#include "recomp.h"

#include "sm64.h"

extern "C" recomp_func_t* get_function(int32_t addr);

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

    // The sound mode: set_sound_mode(index) takes the file select's 0 stereo, 1 mono, 2 headset;
    // save_file_get_sound_mode() gives the one the save file has.
    constexpr int32_t set_sound_mode = game_address(0x80248E08);
    constexpr int32_t save_file_get_sound_mode = game_address(0x8027A5B4);
    constexpr int32_t sound_mode = game_address(0x80226B7F); // u8: the mode audio_set_sound_mode set, the audio's own
    std::atomic<uint32_t> output_wanted = 0;
    uint32_t output_told = 0;   // the game's thread's: what it was last given
    int frames_since_told = 0;
    constexpr int told_again_after = 60; // frames: the game sets its mode from the save file as a file is chosen

    // Calls a game function of one integer argument from a hook, and gives what it returns.
    uint32_t call_game(uint8_t* rdram, recomp_context* ctx, int32_t function, uint32_t argument) {
        const recomp_context saved = *ctx;
        ctx->r4 = static_cast<gpr>(static_cast<int32_t>(argument));
        ctx->r29 = static_cast<gpr>(static_cast<int32_t>((static_cast<uint32_t>(saved.r29) - 0x100) & ~7U));
        get_function(function)(rdram, ctx);
        const auto returned = static_cast<uint32_t>(ctx->r2);
        *ctx = saved;
        return returned;
    }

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

void sm64::set_sound_output(uint32_t choice) {
    output_wanted.store(choice);
}

void sm64::sound_frame(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t wanted = output_wanted.load();
    if (wanted == 0) {
        if (output_told != 0) { // back to the save file's
            call_game(rdram, ctx, set_sound_mode, call_game(rdram, ctx, save_file_get_sound_mode, 0) & 0xFFFF);
            output_told = 0;
        }
        return;
    }
    if (wanted != output_told || ++frames_since_told >= told_again_after) {
        call_game(rdram, ctx, set_sound_mode, wanted - 1);
        static const bool logs = std::getenv("A2AE_SOUND_LOG") != nullptr;
        if (logs && wanted != output_told) {
            std::printf("sound output %u: the game's sound mode now %u\n", wanted, static_cast<unsigned>(MEM_BU(0, sound_mode)));
            std::fflush(stdout);
        }
        output_told = wanted;
        frames_since_told = 0;
    }
}
