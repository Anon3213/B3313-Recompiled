// What the game draws, widened by hooks of the load-time program (live_recomp.cpp's program hooks), the game's own
// state untouched: Level of Detail, the culling of objects at the sides of a wide window, and the HUD at its edges. Both only choose what
// is drawn, which nothing the game plays by or sends to other players reads (research/graphics-options-feasibility.md
// in the workshop says how each was checked, in all three versions).

#include <algorithm>
#include <bit>
#include <array>
#include <atomic>
#include <utility>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "recomp.h"
#include "recompui/recompui.h"

#include "../lua/lua_api.h"

extern "C" recomp_func_t* get_function(int32_t addr);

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

    // ---- The HUD at the window's edges ----
    //
    // The HUD's counters are labels: print_text and print_text_fmt_int add one to the game's list of them (the labels'
    // pointers at 0x80361320, their count an s16 at 0x80331360), and render_text_labels draws them all later, after
    // the rest of the HUD. Each label is noted with the edge of the HUD function that added it, and render_text_labels
    // is then called once for each edge, with only that edge's labels in the list and RT64 told to measure from that
    // edge (RecompFrontend's HUD Placement says how far out the edges are). The camera's icon is drawn at once, and is
    // put at the right edge around its function.
    constexpr int32_t label_list = game_address(0x80361320);
    constexpr int32_t label_count = game_address(0x80331360);
    constexpr int32_t render_text_labels = game_address(0x802D6C88);
    constexpr int32_t display_list_head = game_address(0x8033B06C);
    constexpr size_t labels_most = 52;

    enum class Edge : uint8_t { Middle, Left, Right };
    std::array<Edge, labels_most> label_edges{};
    int16_t labels_before = 0; // the count as the HUD function now running began
    bool drawing_labels = false; // inside the calls made here, which the hook must leave alone

    // RT64's own commands (lib/rt64/include/rt64_extended_gbi.h, as src/lua/lua_draw.cpp writes them): turned on and
    // off by a command the console takes for nothing, under an opcode its microcode has no other use for.
    constexpr uint32_t renderer_hook = 0x00525464;
    constexpr uint32_t renderer_opcode = 0x64;
    constexpr uint32_t renderer_on = 0x10000000 | renderer_opcode;
    constexpr uint32_t renderer_off = 0x20000000;
    constexpr uint32_t set_rectangle_edges = renderer_opcode << 24 | 6;
    constexpr uint32_t set_scissor = renderer_opcode << 24 | 5;
    constexpr uint32_t keep_scissor = renderer_opcode << 24 | 0x17;
    constexpr uint32_t restore_scissor = renderer_opcode << 24 | 0x18;
    constexpr uint32_t origin_left = 0;
    constexpr uint32_t origin_right = 0x400;
    constexpr uint32_t origin_none = 0x800;
    constexpr int32_t screen_width = 320;
    constexpr int32_t screen_height = 240;

    // Has what follows in the game's display list measured from `edge`: the game's 320 pixels at the window's left or
    // right, the scissor opened to the whole window, which the game's own keeps to its middle; or back to its middle.
    void measure_from(uint8_t* rdram, Edge edge) {
        uint32_t origin = origin_none;
        uint32_t moved = 0;
        if (edge == Edge::Left) {
            origin = origin_left;
        } else if (edge == Edge::Right) {
            origin = origin_right;
            moved = static_cast<uint32_t>(-screen_width * 4) << 16;
        }
        std::array<std::array<uint32_t, 2>, 6> words{};
        size_t used = 0;
        words.at(used++) = { renderer_hook, renderer_on };
        if (edge == Edge::Middle) {
            words.at(used++) = { restore_scissor, 0 };
        } else {
            words.at(used++) = { keep_scissor, 0 };
            words.at(used++) = { set_scissor, origin_right << 14 | origin_left << 2 };
            words.at(used++) = { 0, static_cast<uint32_t>(screen_height) * 4 };
        }
        words.at(used++) = { set_rectangle_edges, origin << 12 | origin };
        words.at(used++) = { moved, moved };
        const int32_t head = MEM_W(0, display_list_head);
        for (size_t at = 0; at < used; at++) {
            MEM_W(static_cast<int32_t>(at) * 8, head) = static_cast<int32_t>(words.at(at)[0]);
            MEM_W(static_cast<int32_t>(at) * 8 + 4, head) = static_cast<int32_t>(words.at(at)[1]);
        }
        MEM_W(0, display_list_head) = head + static_cast<int32_t>(used) * 8;
        std::array<uint32_t, 2> off{ renderer_hook, renderer_off };
        MEM_W(0, MEM_W(0, display_list_head)) = static_cast<int32_t>(off[0]);
        MEM_W(4, MEM_W(0, display_list_head)) = static_cast<int32_t>(off[1]);
        MEM_W(0, display_list_head) = MEM_W(0, display_list_head) + 8;
    }

    void note_labels_from(uint8_t* rdram, Edge edge) {
        const auto now = std::clamp<int16_t>(static_cast<int16_t>(MEM_H(0, label_count)), 0, labels_most);
        for (int16_t at = std::clamp<int16_t>(labels_before, 0, now); at < now; at++) {
            label_edges.at(static_cast<size_t>(at)) = edge;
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

// At the entry and the returns of the HUD functions that add labels: the lives at the left edge, and the coins, stars,
// keys and timer at the right.
extern "C" void a2ae_hud_labels_begin(uint8_t* rdram, recomp_context*) {
    labels_before = static_cast<int16_t>(MEM_H(0, label_count));
}

extern "C" void a2ae_hud_left_labels_end(uint8_t* rdram, recomp_context*) {
    note_labels_from(rdram, Edge::Left);
}

extern "C" void a2ae_hud_right_labels_end(uint8_t* rdram, recomp_context*) {
    note_labels_from(rdram, Edge::Right);
}

// Around render_hud_camera_status, which draws the camera's icon at once: the middle is put back only where the right
// edge was set, whatever the setting is by then.
bool camera_at_edge = false;

extern "C" void a2ae_hud_camera_begin(uint8_t* rdram, recomp_context*) {
    camera_at_edge = aspect_expanded.load();
    if (camera_at_edge) {
        measure_from(rdram, Edge::Right);
    }
}

extern "C" void a2ae_hud_camera_end(uint8_t* rdram, recomp_context*) {
    if (std::exchange(camera_at_edge, false)) {
        measure_from(rdram, Edge::Middle);
    }
}

// At render_text_labels's entry: the labels drawn an edge at a time, and the game's own call skipped.
extern "C" void a2ae_hud_labels_draw(uint8_t* rdram, recomp_context* ctx) {
    const std::array<Edge, labels_most> edges = std::exchange(label_edges, {});
    const auto count = std::clamp<int16_t>(static_cast<int16_t>(MEM_H(0, label_count)), 0, labels_most);
    const bool any = std::any_of(edges.begin(), edges.begin() + count, [](Edge edge) { return edge != Edge::Middle; });
    if (drawing_labels || !any || !aspect_expanded.load()) {
        return;
    }
    std::array<int32_t, labels_most> labels{};
    for (int16_t at = 0; at < count; at++) {
        labels.at(static_cast<size_t>(at)) = MEM_W(at * 4, label_list);
    }
    const recomp_context saved = *ctx;
    drawing_labels = true;
    for (const Edge edge : { Edge::Middle, Edge::Left, Edge::Right }) {
        int16_t taken = 0;
        for (int16_t at = 0; at < count; at++) {
            if (edges.at(static_cast<size_t>(at)) == edge) {
                MEM_W(taken * 4, label_list) = labels.at(static_cast<size_t>(at));
                taken++;
            }
        }
        if (taken == 0) {
            continue;
        }
        MEM_H(0, label_count) = taken;
        if (edge != Edge::Middle) {
            measure_from(rdram, edge);
        }
        // As the game calls it, with its own stack: this call's frame is not made yet at its entry.
        *ctx = saved;
        get_function(render_text_labels)(rdram, ctx);
        if (edge != Edge::Middle) {
            measure_from(rdram, Edge::Middle);
        }
    }
    drawing_labels = false;
    *ctx = saved;
    MEM_H(0, label_count) = 0;
    a2ae_lua::skip_hooked_function();
}
