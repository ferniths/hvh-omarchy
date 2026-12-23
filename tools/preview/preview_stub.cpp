// preview_stub.cpp — minimal stubs so the real menu.cpp + style.cpp compile
// and run in a standalone SDL3 window without the game, the bridge file, or
// the internal lib's other subsystems.
//
// This is a preview-only translation unit. It provides the four external
// symbols menu.cpp links against:
//   hvh::settings()                  — a live Settings singleton
//   hvh::read_bridge(snap)           — a fake snapshot with 3 enemies
//   hvh::features::antiaim::last_real_yaw / last_fake_yaw — animated dials
//   hvh::config::{save,load,list,dir} — no-ops so the Config tab links
//
// The fake bridge animates so the Resolver list + header status dot look
// alive. Nothing here touches real memory, the game, or the shm file.

#include "core/settings.hpp"
#include "core/config.hpp"
#include "bridge.hpp"
#include "features/antiaim.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdarg>

namespace hvh {

// --- logger no-ops ---------------------------------------------------------
// menu.cpp includes logger.hpp but makes no LOG/LOGW/LOGE calls in the
// shipped code, so these are dead-weight link stubs. Provide them anyway so
// the target compiles without the real logger.cpp.
namespace logger {
void init() {}
void write(const char*, ...) {}
void warn(const char*, ...) {}
void error(const char*, ...) {}
void shutdown() {}
bool log_throttle(const char*, int) { return false; }
} // namespace logger

// --- settings singleton ----------------------------------------------------
Settings& settings() {
    static Settings s;
    // Pre-enable a couple of things so the preview looks populated.
    s.ragebot.enabled = true;
    s.antiaim.enabled = true;
    s.esp.enabled = true;
    return s;
}

// --- fake bridge snapshot --------------------------------------------------
namespace {
std::chrono::steady_clock::time_point g_t0 = std::chrono::steady_clock::now();
}

f32 g_prev_real_yaw = 0.0f;
f32 g_prev_fake_yaw = 0.0f;

void read_bridge(BridgeSnapshot& out) {
    out = BridgeSnapshot{};
    out.magic = BRIDGE_MAGIC;
    out.version = BRIDGE_VERSION;
    out.ready = 1;
    out.local_health = 90;
    out.local_armor = 100;

    // A slowly climbing tick so the header's "bridge: ready tick=..." line
    // visibly advances.
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - g_t0).count();
    out.tick = (u32)(ms / 16) % 65536;
    out.local_tickbase = out.tick;
    std::memset(out.local_pos, 0, sizeof(out.local_pos));
    out.local_viewangles[0] = 0.0f;
    out.local_viewangles[1] = 90.0f;
    out.local_viewangles[2] = 0.0f;

    // Three fake enemies so the Resolver tab's list has rows.
    static const char* names[3] = { "alpha", "bravo", "charlie" };
    for (u32 i = 0; i < 3; ++i) {
        EnemyEntry& e = out.enemies[i];
        e.slot = i;
        e.team = 2;
        e.health = 60 + (int)(2 * i);
        e.armor = 30;
        e.alive = 1;
        e.pawn = 0xDEAD0000u + i;
        out.enemy_count = 3;
        std::snprintf((char*)e.name, sizeof(e.name), "%s", names[i]);
        e.pos[0] = 120.0f * (i + 1);
        e.pos[1] = 40.0f * i;
        e.pos[2] = 64.0f;
        e.real_yaw = 180.0f + 30.0f * i;
        e.resolver_mode = 0;
        e.resolver_locked = 1;
        e.resolved_yaw = e.real_yaw;
    }

    // Drive the AA visualizer's two arrows so the green/red dials actually
    // move (the real lib feeds these from the antiaim feature).
    const f32 t = (f32)ms * 0.001f;
    g_prev_real_yaw = t * 40.0f;
    g_prev_fake_yaw = t * 40.0f + 120.0f;
}

} // namespace hvh

namespace hvh::features::antiaim {
f32 last_real_yaw() { return hvh::g_prev_real_yaw; }
f32 last_fake_yaw() { return hvh::g_prev_fake_yaw; }
} // namespace hvh::features::antiaim

namespace hvh::config {
const std::string& dir() {
    static const std::string d = "/tmp/hvh-preview";
    return d;
}
bool save(const std::string&) { return true; }
bool load(const std::string&) { return true; }
std::vector<std::string> list() { return { "default", "aggro", "stealth" }; }
bool load_last() { return false; }
} // namespace hvh::config
