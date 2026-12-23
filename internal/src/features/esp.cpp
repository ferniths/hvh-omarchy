// esp.cpp — enemy rendering on the game's swapchain.
//
// render() is called from the Vulkan present hook (vulkan_present.cpp),
// on the render thread, after the menu. It projects every live enemy in
// the latest bridge snapshot to screen via the local viewangles + the
// ImGui display size, and draws box / health / armor / name / distance /
// weapon through the ImGui foreground draw list.
//
// The bridge snapshot is read fresh each frame (read_bridge) so the ESP
// tracks the external's live enemy feed without an extra thread.

#include "features/esp.hpp"
#include "bridge.hpp"
#include "logger.hpp"
#include "core/settings.hpp"
#include "core/math.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace hvh::features::esp {

namespace {

// World -> screen via the local viewangles + display size. Returns false
// when the point is behind the camera.
bool world_to_screen(const BridgeSnapshot& b, const Vec3& p, f32& sx, f32& sy) {
    const f32 dx = p.x - b.local_pos[0];
    const f32 dy = p.y - b.local_pos[1];
    const f32 dz = p.z - b.local_pos[2];
    const f32 dist_xy = std::hypotf(dx, dy);
    if (dist_xy < 0.01f) return false;

    const f32 yaw_r   = b.local_viewangles[1] * DEG2RAD;
    const f32 pitch_r = b.local_viewangles[0] * DEG2RAD;
    const f32 c_y = std::cosf(yaw_r),   s_y = std::sinf(yaw_r);
    const f32 c_p = std::cosf(pitch_r), s_p = std::sinf(pitch_r);

    // Rotate the target into the camera's local frame.
    const f32 lx  =  dx * c_y + dy * s_y;
    const f32 ly0 = -dx * s_y + dy * c_y;
    const f32 depth = dz * c_p - ly0 * s_p; // depth after the pitch
    const f32 ly2  =  dz * s_p + ly0 * c_p;

    if (depth < 1.0f) return false; // behind the camera

    const f32 w = ImGui::GetIO().DisplaySize.x;
    const f32 h = ImGui::GetIO().DisplaySize.y;
    // Approximate vertical FOV of 90° (CS2 default). The ponytail
    // upgrade path is feeding a real view-proj matrix from the SDK.
    const f32 scale = h / (2.0f * std::tanf(45.0f * DEG2RAD));
    sx = w * 0.5f + (lx / depth) * scale;
    sy = h * 0.5f - (ly2 / depth) * scale;
    return true;
}

} // namespace

void render() {
    auto& esp = settings().esp;
    if (!esp.enabled) return;

    auto& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f) return;

    BridgeSnapshot b;
    read_bridge(b);
    if (!b.ready || b.enemy_count == 0) return;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec4 col(esp.colors[0] / 255.0f, esp.colors[1] / 255.0f,
                     esp.colors[2] / 255.0f, esp.colors[3] / 255.0f);
    const ImU32 line = ImGui::ColorConvertFloat4ToU32(col);
    const ImU32 dim  = ImGui::ColorConvertFloat4ToU32({ col.x, col.y, col.z, col.w * 0.5f });

    for (u32 i = 0; i < b.enemy_count && i < BRIDGE_MAX_ENEMIES; ++i) {
        const EnemyEntry& e = b.enemies[i];
        if (!e.alive || e.pawn == 0) continue;

        const f32 head_h = HITBOX_HEIGHTS[0];
        const Vec3 feet{ e.pos[0], e.pos[1], e.pos[2] };
        const Vec3 head{ feet.x, feet.y, feet.z + head_h };

        f32 fx, fy, hx, hy;
        if (!world_to_screen(b, feet, fx, fy)) continue;
        if (!world_to_screen(b, head, hx, hy)) continue;

        const f32 box_h = std::fabs(fy - hy);
        if (box_h < 2.0f) continue;
        const f32 box_w = box_h * 0.6f; // ponytail: fixed aspect
        const f32 x0 = (fx + hx) * 0.5f - box_w * 0.5f;
        const f32 y0 = std::min(fy, hy);
        const f32 x1 = x0 + box_w;
        const f32 y1 = y0 + box_h;

        if (esp.box) {
            if (esp.box_fill) dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), dim, 2.0f);
            dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), line, 2.0f, 0, 1.5f);
        }

        if (esp.health) {
            const f32 hh = box_h * (e.health > 100 ? 1.0f : (f32)e.health / 100.0f);
            const f32 bh = 4.0f, bx = x0 - bh - 2.0f;
            dl->AddRectFilled(ImVec2(bx, y1 - hh), ImVec2(bx + bh, y1),
                              IM_COL32(60, 220, 60, 255), 1.0f);
            dl->AddRect(ImVec2(bx, y0), ImVec2(bx + bh, y1),
                        IM_COL32(255, 255, 255, 90), 1.0f, 0, 1.0f);
        }

        char label[64];
        if (esp.name) {
            char nm[33];
            int n = 0;
            while (n < 32 && e.name[n]) { nm[n] = (char)e.name[n]; ++n; }
            nm[n] = 0;
            dl->AddText(ImVec2(x0, y0 - 16.0f), line, nm);
        }
        if (esp.distance) {
            const f32 dist = std::hypotf(e.pos[0] - b.local_pos[0], e.pos[1] - b.local_pos[1]);
            std::snprintf(label, sizeof(label), "%.0f", dist);
            dl->AddText(ImVec2(x0, y1 + 2.0f), line, label);
        }
        if (esp.weapon) {
            std::snprintf(label, sizeof(label), "w%d", e.weapon);
            dl->AddText(ImVec2(x0, y1 + 14.0f), line, label);
        }
        if (esp.armor) {
            std::snprintf(label, sizeof(label), "a%d", e.armor);
            dl->AddText(ImVec2(x1 + 4.0f, y0), line, label);
        }
    }
}

} // namespace hvh::features::esp
