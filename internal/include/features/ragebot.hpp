// ragebot.hpp — silent-aim target selection.
//
// Scans the snapshot's enemies, ranks candidates by distance to the
// crosshair within the FOV cone, applies the hitbox combo, and writes the
// chosen target's silent-aim angles into the usercmd's silent_aim slot.
//
// The pipeline (run(), in order):
//   1. gate on cfg.ragebot.enabled + a live enemy + the crosshair aim
//   2. scan enemies in the snapshot: alive, visible, in the FOV cone
//   3. rank by (distance, hitbox-priority damage estimate)
//   4. pick the target, set ref.silent_aim[3] + silent_aim_fired = 1
//
// nospread + auto-stop are expressed as flags the caller (the hook) and
// the exploits feature consume; the ragebot itself only writes angles.
// The actual spread/recoil zeroing is in usercmd_ref::force_no_spread
// when the offsets are resolved.

#pragma once
#include "bridge.hpp"
#include "usercmd_ref.hpp"
#include "core/settings.hpp"

namespace hvh::features::ragebot {

// Pick a target and write silent-aim angles into ref when one is chosen.
// No-op when the ragebot is disabled. The caller is responsible for
// apply_silent_aim() when ref.silent_aim_fired is set.
void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s);

} // namespace hvh::features::ragebot
