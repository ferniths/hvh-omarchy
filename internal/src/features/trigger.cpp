// trigger.cpp — crosshair triggerbot.
//
// Fires when the crosshair is within the triggerbot's radius on a live,
// visible enemy, gated by a hit-chance probability + an optional delay.
// The trigger writes the IN_ATTACK button into the usercmd (ref.buttons)
// when it fires. It does not own the silent-aim angles — those belong to
// the ragebot. When the trigger is on and the ragebot is off, the trigger
// points the wire viewangles toward the hit point so the shot lands.
//
// The fire decision is random (probability% via
// std::uniform_int_distribution over [0,99]) so the trigger does not
// fire on every tick the crosshair sits on a target. A per-slot
// last-fire tick index (g_last_fire_tick, sized BRIDGE_MAX_ENEMIES)
// enforces a minimum `delay` ticks between fires at the *same* target;
// the crosshair on-target counter still handles the "first fire" gate.
// When nospread is set the wire roll is zeroed before the shot so the
// engine's inaccuracy cone collapses around the aim point.

#include "features/trigger.hpp"
#include "features/resolver.hpp"
#include "core/math.hpp"
#include "logger.hpp"
#include "usercmd_ref.hpp"

#include <cmath>
#include <cstdlib>
#include <cfloat>
#include <random>

namespace hvh::features::trigger {

namespace {

constexpr u32 BTN_ATTACK = 0x0002;

std::mt19937 g_rng{ (u32)std::random_device{}() };

// Per-slot tick the crosshair has been on that enemy, for the delay.
int g_on_target_ticks[BRIDGE_MAX_ENEMIES] = {};

// Per-slot last-fire tick index, for the delay: after firing at a target,
// don't fire at the *same* slot again for `delay` ticks. Reset to 0 when
// the trigger is off so a re-enable starts fresh.
i32 g_last_fire_tick[BRIDGE_MAX_ENEMIES] = {};

} // namespace

void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s) {
    auto& tb = s.triggerbot;
    if (!tb.enabled || !b.ready) {
        // Reset the on-target counters when the trigger is off so a
        // re-enable starts the delay fresh.
        if (!tb.enabled) {
            for (auto& t : g_on_target_ticks) t = 0;
            for (auto& t : g_last_fire_tick) t = 0;
        }
        return;
    }

    const f32 my_yaw = b.local_viewangles[1];
    const f32 my_pitch = b.local_viewangles[0];
    const Vec3 me{ b.local_pos[0], b.local_pos[1], b.local_pos[2] };

    // Reset all on-target counters, then bump the ones the crosshair is
    // currently inside the radius of.
    for (auto& t : g_on_target_ticks) t = 0;

    u32 best_slot = 0xFFFFFFFF;
    f32 best_dist = FLT_MAX;

    for (u32 i = 0; i < b.enemy_count && i < BRIDGE_MAX_ENEMIES; ++i) {
        const EnemyEntry& e = b.enemies[i];
        if (!e.alive || e.pawn == 0) continue;
        if (tb.nospread && e.visible == 0) continue; // nospread: only fire on visible

        const Vec3 enemy{ e.pos[0], e.pos[1], e.pos[2] };
        const f32 dist = std::sqrtf(std::powf(enemy.x - me.x, 2) + std::powf(enemy.y - me.y, 2) + std::powf(enemy.z - me.z, 2));
        if (dist > 5000.0f) continue; // ponytail: 5000u hard range cap

        // Is the enemy inside the crosshair cone? Use the triggerbot's
        // own radius (a small cone) rather than the ragebot's FOV.
        const f32 target_yaw = std::atan2f(enemy.y - me.y, enemy.x - me.x) * RAD2DEG;
        f32 dyaw = std::fabs(norm_yaw(target_yaw - my_yaw));
        if (dyaw > tb.crosshair_radius) continue;

        const f32 target_pitch = -std::atan2f(enemy.z - me.z,
                                             std::hypotf(enemy.x - me.x, enemy.y - me.y)) * RAD2DEG;
        const f32 dpitch = std::fabs(norm_yaw(target_pitch - my_pitch));
        if (dpitch > tb.crosshair_radius) continue;

        // Inside the cone: this is the candidate. Track the delay counter.
        const int slot = (int)e.slot;
        if (slot >= 0 && slot < (int)(sizeof(g_on_target_ticks)/sizeof(int))) {
            g_on_target_ticks[slot] = (g_on_target_ticks[slot] == 0) ? 1
                                                                     : g_on_target_ticks[slot] + 1;
        }

        if (dist < best_dist) { best_dist = dist; best_slot = e.slot; }
    }

    if (best_slot == 0xFFFFFFFF) return; // nothing under the crosshair

    const int slot = (int)best_slot;
    if (slot < 0 || slot >= (int)(sizeof(g_on_target_ticks)/sizeof(int))) return;

    // Delay gate: the crosshair must have been on this target for at
    // least tb.delay ticks before the first fire is allowed.
    if (g_on_target_ticks[slot] <= (int)tb.delay) return;

    // Per-slot last-fire gate: after firing at this slot, don't fire at
    // it again for tb.delay ticks. (The on-target counter resets every
    // tick the crosshair isn't on the target, so a target that leaves
    // the cone and re-enters also re-arms naturally; this gate is for
    // the "still in the cone, just don't spam" case.)
    if (g_last_fire_tick[slot] != 0 &&
        (i32)b.tick - g_last_fire_tick[slot] <= (i32)tb.delay) {
        return;
    }

    // Probability gate: fire with tb.probability% chance this tick.
    std::uniform_int_distribution<int> prob_dist(0, 99);
    const int roll = prob_dist(g_rng);
    if (roll >= (int)tb.probability) return;

    // Fire.
    if (logger::log_throttle("trigger_fired", 5000)) {
        LOG("trigger: fired at slot=%d dist=%.1f", slot, best_dist);
    }
    g_last_fire_tick[slot] = (i32)b.tick;
    cmd.buttons |= BTN_ATTACK;
    if (tb.nospread) {
        // Point the wire viewangles at the target so the nospread
        // correction has a clean aim to work from.
        const EnemyEntry& e = b.enemies[slot];
        const f32 yaw = std::atan2f(e.pos[1] - me.y, e.pos[0] - me.x) * RAD2DEG;
        const f32 pitch = -std::atan2f(e.pos[2] - me.z,
                                      std::hypotf(e.pos[0] - me.x, e.pos[1] - me.y)) * RAD2DEG;
        cmd.silent_aim[0] = pitch;
        cmd.silent_aim[1] = norm_yaw(yaw);
        cmd.silent_aim[2] = 0.0f;
        cmd.silent_aim_fired = 1.0f;
        // Zero the wire roll so the engine's inaccuracy cone collapses
        // around the aim point. The full spread-seed sweep (velocity's
        // find_spread_correction) lands behind schema::ready() — until
        // then this is the degraded roll-zero path.
        force_no_spread(cmd);
    }
}

} // namespace hvh::features::trigger
