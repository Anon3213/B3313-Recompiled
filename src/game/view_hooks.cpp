// What the game draws, widened by hooks of the load-time program (live_recomp.cpp's program hooks), the game's own
// state untouched: Level of Detail, and the culling of objects at the sides of a wide window. Both only choose what
// is drawn, which nothing the game plays by or sends to other players reads (research/graphics-options-feasibility.md
// in the workshop says how each was checked, in all three versions).

#include <algorithm>
#include <bit>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "recomp.h"
#include "recompui/recompui.h"

#include "sm64.h"

namespace {
    using sm64::game_address;

    std::atomic<sm64::Detail> detail = sm64::Detail::Original;
    std::atomic<bool> aspect_expanded = false;

    // Past the console's 8 MB, where neither the game nor this program's Lua layer (0x80A00000 to 0x80E10000) keeps
    // anything, and below the 16 MB RT64 reads: the level of detail's copy of a node.
    constexpr int32_t node_copy = game_address(0x80F00000);

    // GraphNodeLevelOfDetail: the children at 0x10, the near and far ends of the range it is drawn in, s16s at 0x14
    // and 0x16, units ahead of the camera; 0x18 bytes in all.
    constexpr int32_t node_size = 0x18;
    constexpr int32_t node_near = 0x14;
    constexpr int32_t node_far = 0x16;
    constexpr int detail_scale = 4;

    // Troll Engine's widescreen factor, the f32 its pause menu's aspect setting changes, which obj_is_in_view widens
    // its culling by (1 unless the player chose otherwise there).
    constexpr int32_t troll_aspect = game_address(0x807FFFD8);
    float aspect_before = 1;

    // A2AE_VIEW_LOG: how many nodes had their range widened, and culling tests widened, printed every 1000 of each, for
    // a test to see the hooks at work where pictures cannot be compared.
    const bool logs = std::getenv("A2AE_VIEW_LOG") != nullptr;
    unsigned long widened_nodes = 0;
    unsigned long widened_culls = 0;

    void count(unsigned long& counter, const char* what) {
        if (logs && ++counter % 1000 == 0) {
            std::printf("view hooks: %lu %s widened\n", counter, what);
            std::fflush(stdout);
        }
    }

    int16_t widened(int16_t end) {
        if (end <= 0) {
            return end; // nothing more is drawn behind the camera
        }
        if (detail.load() == sm64::Detail::Highest) {
            return INT16_MAX;
        }
        return static_cast<int16_t>(std::min<int32_t>(end * detail_scale, INT16_MAX));
    }
} // namespace

void sm64::set_detail(Detail now) {
    detail.store(now);
}

void sm64::set_aspect_expanded(bool expanded) {
    aspect_expanded.store(expanded);
}

// At geo_process_level_of_detail's entry, which reads its node's range and children before it draws any child, and
// nothing after: it is given a copy of the node with the range widened, so the shared node itself is never written.
// A node nested in its children is copied over the same place only once the outer one is done with it.
extern "C" void a2ae_level_of_detail(uint8_t* rdram, recomp_context* ctx) {
    if (detail.load() == sm64::Detail::Original) {
        return;
    }
    const auto node = static_cast<int32_t>(ctx->r4);
    for (int32_t at = 0; at < node_size; at += 4) {
        MEM_W(at, node_copy) = MEM_W(at, node);
    }
    MEM_H(node_near, node_copy) = widened(static_cast<int16_t>(MEM_H(node_near, node)));
    MEM_H(node_far, node_copy) = widened(static_cast<int16_t>(MEM_H(node_far, node)));
    ctx->r4 = static_cast<gpr>(node_copy);
    count(widened_nodes, "level-of-detail nodes");
}

// Around obj_is_in_view: the game culls to its own 4:3 view, so in a wider window objects at the sides appeared late.
// Its widescreen factor is widened by the window's own for that one test, and put back.
extern "C" void a2ae_cull_begin(uint8_t* rdram, recomp_context*) {
    constexpr float game_aspect = 4.0F / 3.0F;
    aspect_before = std::bit_cast<float>(MEM_W(0, troll_aspect));
    if (!aspect_expanded.load()) {
        return;
    }
    int width = 0;
    int height = 0;
    recompui::get_window_size(width, height);
    if (width <= 0 || height <= 0) {
        return;
    }
    const float wider = std::max(static_cast<float>(width) / static_cast<float>(height) / game_aspect, 1.0F);
    MEM_W(0, troll_aspect) = std::bit_cast<int32_t>(aspect_before * wider);
    count(widened_culls, "culling tests");
}

extern "C" void a2ae_cull_end(uint8_t* rdram, recomp_context*) {
    MEM_W(0, troll_aspect) = std::bit_cast<int32_t>(aspect_before);
}
