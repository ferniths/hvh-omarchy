// resolver.hpp — decide each enemy's real yaw from animgraph state.
//
// The external carries anim_parity + anim_start_time + real_yaw in every
// enemy entry. The resolver picks which yaw is the "current" one the
// server will resolve a shot against, given the resolver mode + a brute
// window. Its output is written back into the entry's `resolved_yaw` and
// `resolver_locked` so the ragebot and antiaim can consume it without
// re-running the decision.
//
// run() is called once per tick, before the ragebot, in the CreateMove
// pipeline. It is a pure decision: no memory writes beyond the
// (caller-owned) snapshot entries, so it is safe to run on the usercmd
// thread.

#pragma once
#include "bridge.hpp"
#include "usercmd_ref.hpp"
#include "core/settings.hpp"
#include "core/math.hpp"   // Vec3, norm_yaw, angle_diff

namespace hvh::features::resolver {

// Fill resolved_yaw + resolver_locked + resolver_mode on every live enemy
// entry in the snapshot. No-op when the resolver is disabled or when the
// bridge carries no enemies.
void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s);

// The yaw the resolver has committed for a given entry this tick.
// Returns real_yaw when the resolver is off (no lockout).
f32 committed(const EnemyEntry& e, const Settings& s);

// Yaw from `self` to where `e` will be `ticks` (0.016s each) from now,
// projected through the enemy's own velocity. Used to lead a moving
// target so a shot that lands 1-2 server ticks late still hits where
// the enemy is, not where it was.
f32 lead_yaw_from(const Vec3& self, const EnemyEntry& e, f32 ticks);

// The last per-enemy resolved pose this tick: the yaw the resolver
// committed for entry `idx` (same contract as `committed`, but the
// resolver's per-tick decision rather than a fresh re-computation).
// Used by the antiaim's backstab-avoidance to aim the fake yaw at the
// enemy's *resolved* direction instead of its networked real_yaw.
f32 resolved_yaw_for(const EnemyEntry& e);

} // namespace hvh::features::resolver
