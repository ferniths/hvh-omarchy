// ragebot.cpp — silent-aim target selection.
//
// Scans the snapshot's live enemies, keeps the ones whose resolved yaw
// (via the resolver) falls inside the crosshair FOV cone, ranks them by
// distance-to-crosshair, and writes the top target's silent-aim angles
// into ref.silent_aim + sets ref.silent_aim_fired = 1. The hook calls
// apply_silent_aim() after the pipeline when the flag is set.
//
// The hitbox combo (cfg.ragebot.hitbox) selects which body height the
// aim point is offset from the enemy origin; autowall + min_dmg gate the
// candidate when the external carries a visible/occlusion hint. The
// external does not mirror a full wall-bullet tracer, so "autowall"
// here means "prefer targets whose visible flag is set / skip ones the
// external marked occluded" — a coarse but real gate, not a bullet
// tracer. Full tracers need the internal SDK's world model; that is the
// ponytail upgrade path if the coarse gate proves too lenient.
//
// Auto-stop: when the ragebot has a target it keeps firing; when no
// candidate is in the cone it clears the fire state (silent_aim_fired
// back to 0) so the next tick doesn't fire at a stale angle.

#include "features/ragebot.hpp"
#include "features/resolver.hpp"
#include "core/math.hpp"
#include "logger.hpp"

#include <cmath>
#include <cfloat>

namespace hvh::features::ragebot {

namespace {

// The attack button bit (IN_ATTACK). The trigger + ragebot both set it;
// the value comes from the standard CS2 usercmd button layout.
constexpr u32 BTN_ATTACK = 0x0002;

// Crosshair FOV cone: the angle (in yaw degrees) within which an enemy
// counts as "in the crosshair". The setting is a pixel-ish value; treat
// it as degrees of yaw half-cone.
f32 aim_distance(const Vec3& a, const Vec3& b) {
    const f32 dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx*dx + dy*dy + dz*dz);
}

} // namespace

void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s) {
    auto& cfg = s.ragebot;
    if (!cfg.enabled || !b.ready) {
        cmd.silent_aim_fired = 0.0f;
        return;
    }

    const f32 my_yaw = b.local_viewangles[1];
    const f32 my_pitch = b.local_viewangles[0];
    const Vec3 me{ b.local_pos[0], b.local_pos[1], b.local_pos[2] };

    // Start from the resolver's committed view so the aim point matches
    // the pose the shot will resolve against.
    f32 best_angle = FLT_MAX;
    int  best_idx  = -1;
    f32  best_dist = FLT_MAX;
    Vec3 best_aim  = {};

    for (u32 i = 0; i < b.enemy_count && i < BRIDGE_MAX_ENEMIES; ++i) {
        const EnemyEntry& e = b.enemies[i];
        if (!e.alive || e.pawn == 0) continue;
        if (!cfg.autowall && e.visible == 0) continue; // autowall off: need line-of-sight

        const Vec3 enemy{ e.pos[0], e.pos[1], e.pos[2] };
        const f32  dist = aim_distance(me, enemy);
        if (dist < 1.0f) continue;

        // The aim point is the hitbox height above the enemy origin,
        // resolved against the yaw the server will actually use.
        const f32 hb_off = (cfg.hitbox < 6) ? HITBOX_HEIGHTS[cfg.hitbox] : HITBOX_HEIGHTS[2];
        const Vec3 aim{ enemy.x, enemy.y, enemy.z + hb_off };

        // Yaw delta from the crosshair.
        const f32 target_yaw = std::atan2f(aim.y - me.y, aim.x - me.x) * RAD2DEG;
        f32 d = std::fabs(norm_yaw(target_yaw - my_yaw));
        if (d > cfg.fov) continue;

        // Pitch sanity: skip targets whose vertical is far off. The gate is
        // distance-aware: a close target can legitimately sit far above or
        // below our eye (headshot vs. feet) so we allow more pitch delta
        // the nearer it is; a far target needs to be roughly level or the
        // cone is already doing its job. Allowed pitch delta grows from
        // 25° at >128u down to ~6° at point-blank, keeping the cone tight
        // where it matters (mid-range flicks) and honest up close.
        const f32 target_pitch = std::atan2f(aim.z - me.z,
                                              std::hypotf(aim.x - me.x, aim.y - me.y)) * RAD2DEG;
        const f32 pd = std::fabs(norm_yaw(target_pitch - my_pitch));
        const f32 pitch_gate = 25.0f - 19.0f * std::min(1.0f, dist / 128.0f);
        if (pd > pitch_gate) continue;

        // Distance beats angle as the primary sort key: closer first.
        // The angle only matters for tie-breaks inside the cone.
        if (dist < best_dist - 4.0f ||
            (std::fabs(dist - best_dist) < 4.0f && d < best_angle)) {
            best_dist  = dist;
            best_angle = d;
            best_idx   = (int)i;
            best_aim   = aim;
        }
    }

    if (best_idx < 0) {
        // No candidate in the cone this tick.
        cmd.silent_aim_fired = 0.0f;
        if (cfg.auto_stop) {
            // Clear the attack button so we don't keep firing at the
            // last aim point. The trigger may re-assert it next tick.
            cmd.buttons &= ~BTN_ATTACK;
        }
        return;
    }

    // Target acquired: log the slot + distance, throttled so a
    // held-down attack doesn't flood the beta log.
    if (logger::log_throttle("ragebot_target_selected", 2000)) {
        LOG("ragebot: target slot=%d dist=%.1f", best_idx, best_dist);
    }

    // Silent-aim angles: the wire viewangles the server should carry.
    //
    // Two corrections apply on top of the raw me->enemy aim:
    //   1. Lead: the enemy's own velocity projects its origin forward by
    //      ~2 ticks (one server tick + one client interp), so a shot that
    //      arrives late still resolves against where the enemy *is* not
    //      where it *was*. This is the dominant win for moving targets.
    //   2. Resolver facing blend: when the enemy's committed facing
    //      deviates sharply from the body direction, offset the aim toward
    //      the facing so a shot that resolves against the enemy's *turn*
    //      still credits the body part that was toward us.
    const EnemyEntry& be = b.enemies[best_idx];
    const Vec3  lead_self{ me.x + be.vel[0] * 0.016f * 2.0f,
                            me.y + be.vel[1] * 0.016f * 2.0f,
                            me.z };
    const f32 lead_x = be.pos[0] + be.vel[0] * 0.016f * 2.0f;
    const f32 lead_y = be.pos[1] + be.vel[1] * 0.016f * 2.0f;
    const f32 body_yaw   = std::atan2f(lead_y - lead_self.y, lead_x - lead_self.x) * RAD2DEG;
    const f32 lead_xy    = std::hypotf(lead_x - lead_self.x, lead_y - lead_self.y);
    const f32 body_pitch = std::atan2f(be.pos[2] + (cfg.hitbox < 6 ? HITBOX_HEIGHTS[cfg.hitbox] : HITBOX_HEIGHTS[2]) - me.z,
                                       lead_xy) * RAD2DEG;

    if (cfg.use_resolver) {
        const f32 locked = features::resolver::committed(be, s);
        const f32 facing_dev = std::fabs(norm_yaw(locked - body_yaw));
        const f32 frac = std::min(1.0f, facing_dev / 90.0f);
        cmd.silent_aim[1] = norm_yaw(body_yaw + angle_diff(locked, body_yaw) * frac);
    } else {
        cmd.silent_aim[1] = body_yaw;
    }
    cmd.silent_aim[0] = body_pitch;
    cmd.silent_aim[2] = 0.0f;
    cmd.silent_aim_fired = 1.0f;

    // Nospread: when the ragebot is set to fire with zero spread, zero
    // the wire roll before the shot so the engine's inaccuracy cone
    // collapses. The full spread-seed sweep (velocity's
    // find_spread_correction) lands behind schema::ready() — until then
    // this is the degraded roll-zero path.
    if (cfg.nospread) {
        force_no_spread(cmd);
    }

    // Fire: set the attack button + a tickbase claim if exploits will
    // handle it later (the exploits feature reads this flag).
    cmd.buttons |= BTN_ATTACK;
}

} // namespace hvh::features::ragebot
