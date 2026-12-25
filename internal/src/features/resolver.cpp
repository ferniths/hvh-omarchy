// resolver.cpp — pick each enemy's real yaw from the animgraph parity.
//
// The external mirrors `anim_parity` (low bits of the animgraph's
// m_nAnimParity) + `real_yaw` (the local pose's yaw at the last resolved
// tick) in every entry. The resolver decides which yaw the server will
// actually resolve a shot against, per the resolver mode:
//
//   0 default      — real_yaw, locked while the parity is stable. A new
//                    parity flips `resolver_locked` back to 0 for one
//                    tick so the shot goes to the (possibly) fresh pose.
//   1 brute        — brute-force window: hold the last committed yaw
//                    across a window of s.resolver.brute ticks after a
//                    parity flip, then re-check. Absorbs single-tick
//                    animgraph desyncs that would otherwise make the
//                    shot miss.
//   2 animation    — same as default but the lockout is extended while
//                    the anim_start_time delta is under one tick (the
//                    anim is settling), so the first shot after a
//                    stance change goes to the pre-change pose.
//   3 shot_based   — commit the yaw that was current at the last
//                    committed shot tick (tracked in a per-slot
//                    array); between shots the committed value holds.
//
// The decision is written into the *snapshot's* copy of the entry
// (resolved_yaw / resolver_locked / resolver_mode). The caller owns the
// snapshot, so the write is safe; the ragebot + antiaim read the
// committed yaw through resolver::committed() without re-running the
// decision.
//
// No reads from the live bridge inside run(): the snapshot is the only
// source, so the resolver never observes a torn frame.

#include "features/resolver.hpp"
#include "core/math.hpp"
#include "logger.hpp"

#include <cmath>

namespace hvh::features::resolver {

namespace {

// Per-slot last committed yaw + the tick it was committed at, for the
// shot_based mode. 64 slots to match BRIDGE_MAX_ENEMIES.
constexpr int SLOTS = BRIDGE_MAX_ENEMIES;
f32 g_committed_yaw[SLOTS] = {};
i32 g_committed_tick[SLOTS] = {};

// Last-seen parity per slot, so a flip is detected exactly once.
u32 g_last_parity[SLOTS] = {};

} // namespace

f32 committed(const EnemyEntry& e, const Settings& s) {
    if (!s.resolver.enabled) return e.real_yaw;
    // When the resolver is on, the entry's resolved_yaw is the answer the
    // run() decision produced this tick. A zero lockout means the entry
    // is in a fresh pose and we fall back to real_yaw.
    return e.resolver_locked ? e.resolved_yaw : e.real_yaw;
}

// Velocity-corrected yaw: where the enemy's origin will be `t` ticks
// from now, projected from our own position. Used by the resolver and
// the ragebot so a shot that arrives late (network tick latency) still
// resolves against where the target *is*, not where it was. `t` is the
// estimated ticks between the usercmd we're building and the shot
// landing on the server; 2 is a reasonable default for CS2's 64-tick
// server + client interp.
f32 lead_yaw_from(const Vec3& self, const EnemyEntry& e, f32 ticks) {
    const f32 sx = self.x + e.vel[0] * 0.016f * ticks;
    const f32 sy = self.y + e.vel[1] * 0.016f * ticks;
    const f32 tx = e.pos[0] + e.vel[0] * 0.016f * ticks;
    const f32 ty = e.pos[1] + e.vel[1] * 0.016f * ticks;
    return std::atan2f(ty - sy, tx - sx) * RAD2DEG;
}

f32 resolved_yaw_for(const EnemyEntry& e) {
    // The committed yaw written into the snapshot this tick; real_yaw when
    // the entry was never resolved (resolver off or a dead slot).
    return e.resolver_locked ? e.resolved_yaw : e.real_yaw;
}

void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s) {
    if (!s.resolver.enabled) return;

    const u32 tick = b.tick;
    const i32 tickbase = (i32)tick;

    for (u32 i = 0; i < b.enemy_count && i < SLOTS; ++i) {
        // A dead or untracked slot carries zero parity; skip it. The
        // entry's resolved fields stay at whatever the previous tick
        // wrote, which is the safe "hold" behaviour. `b` is a local
        // copy taken at the top of the hook, so the writes below are
        // safe (const-ref is the run() contract, not the storage).
        EnemyEntry& e = const_cast<EnemyEntry&>(b.enemies[i]);
        if (!e.alive || e.pawn == 0) continue;

        const int slot = (int)e.slot;
        if (slot < 0 || slot >= SLOTS) continue;

        const u32 parity = e.anim_parity;
        const bool flipped = (g_last_parity[slot] != parity);
        g_last_parity[slot] = parity;

        switch (s.resolver.mode) {
        case 1: // brute — hold the last committed yaw across the window
        {
            const i32 since = tickbase - g_committed_tick[slot];
            if (flipped || since > (i32)s.resolver.brute) {
                // A flip (or the window expiring) re-commits now. Lead the
                // enemy by ~2 ticks through its own velocity so the held
                // yaw is where it *will be* when the shot resolves, not
                // where it was at the flip.
                const Vec3 me{ b.local_pos[0], b.local_pos[1], b.local_pos[2] };
                g_committed_yaw[slot]    = lead_yaw_from(me, e, 2.0f);
                g_committed_tick[slot]   = tickbase;
            }
            e.resolved_yaw    = g_committed_yaw[slot];
            e.resolver_locked = 1;
            break;
        }
        case 2: // animation — extend the lockout while the anim is settling
        {
            // anim_start_time is the tick the current stance began. A
            // delta under one tick means the pose is still settling: the
            // shot should go to the pre-settle yaw (the committed one).
            const bool settling = (tickbase - (i32)e.anim_start_time) <= 1;
            if (flipped && !settling) {
                g_committed_yaw[slot]  = e.real_yaw;
                g_committed_tick[slot] = tickbase;
            } else if (flipped && settling) {
                // Hold the previous committed value through the settle
                // window; do not update the yaw.
            }
            e.resolved_yaw    = g_committed_yaw[slot];
            e.resolver_locked = 1;
            break;
        }
        case 3: // shot_based — hold the yaw committed at the last shot
        {
            // The ragebot sets e.resolver_locked = 0 on a fired tick
            // (it claims a new aim point). When the flag is clear we
            // commit now; otherwise we keep the previous value so the
            // shot resolves against the pose that was aimed at.
            if (!e.resolver_locked || flipped) {
                const Vec3 me{ b.local_pos[0], b.local_pos[1], b.local_pos[2] };
                g_committed_yaw[slot]  = lead_yaw_from(me, e, 2.0f);
                g_committed_tick[slot] = tickbase;
            }
            e.resolved_yaw    = g_committed_yaw[slot];
            e.resolver_locked = 1;
            break;
        }
        case 0: // default — real yaw, one-tick lockout on a flip
        default: {
            e.resolved_yaw    = e.real_yaw;
            e.resolver_locked = flipped ? 0 : 1;
            break;
        }
        }

        e.resolver_mode = s.resolver.mode;
    }
}

} // namespace hvh::features::resolver
