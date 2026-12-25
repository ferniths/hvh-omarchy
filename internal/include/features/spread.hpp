// spread.cpp — nospread via the spread-seed brute force (velocity's
// shared::find_spread_correction, ported) + the velocity-spread
// tickbase sweep (correct_spread).
//
// The engine's spread model is deterministic per tick: given the view
// angles, the tick number, and the weapon's accuracy/spread/recoil state,
// `get_tick_view_angles` produces a 32-bit seed and
// `weapon_calculate_spread` produces the inaccuracy vector. The trick:
// sweep pitch in half-degree steps (0..360), compute the spread for each,
// and return the pitch whose spread vector collapses to ~zero. The
// corrected aim angle carries the spread-free seed, so the engine's
// bullet-direction calculation lands on target.
//
// This lives behind two pattern-resolved function pointers
// (offsets::get_tick_view_angles / offsets::weapon_calculate_spread). When
// either is null the sweep degrades to the roll-zero fallback in
// usercmd_ref::force_no_spread — the caller never sees a different
// contract.
//
// correct_spread is the full path: it always applies the force_no_spread
// roll-zero (last resort), then, schema-gated, the aim-velocity +
// airborne gates, the tickbase [-4, 0] velocity-spread sweep, and the
// seed pitch/roll sweep at the chosen claim tick.
 
#pragma once
#include "bridge.hpp"
#include "core/settings.hpp"
#include "usercmd_ref.hpp"

namespace hvh::features::spread {

// Sweep for the zero-spread pitch. Returns false when the patterns are
// not live (the caller falls back to the degraded path).
//
// `aim_pitch` is the caller's intended aim pitch (degrees). `tick` is
// the local tickbase. `accuracy`/`sp`/`recoil` are the weapon's current
// inaccuracy state (read by the caller via schema fields when live;
// zeros when degraded). `item_def` is the active weapon's
// item_definition_index. `out_pitch` receives the corrected pitch.
bool find_spread_correction(f32 aim_pitch, u32 tick,
                            f32 accuracy, f32 sp, f32 recoil,
                            i32 item_def, i32 num_bullets,
                            f32& out_pitch);

// The real nospread path, run from the pipeline when
// ragebot.nospread || triggerbot.nospread is on (the settings gate is
// re-checked inside, so the function is safe to call unconditionally).
//
// Contract: always leaves the usercmd in a sane state.
//   1. force_no_spread(cmd) — roll-zero, applied first (last-resort path)
//   2. aim-velocity gate — fast crosshair (previous-tick viewangles via a
//      static): the flick inaccuracy is already dominant, skip
//   3. airborne gate — local z-velocity non-zero (schema's
//      m_vecAbsVelocity, else a local_pos-z delta fallback): the air
//      budget is already huge, skip
//   4. inaccuracy budget — the pawn's m_flSpread / m_flInaccuracy
//      (schema live): both ~0 means the cone is collapsed, skip
//   5. tickbase sweep [-4, 0] — the claim tick whose historical
//      forward/sidestep signature opposes the current one (velocity
//      spread correction); written to cmd.tickbase when it wins
//   6. seed sweep — the pitch/roll correction at the chosen claim tick,
//      written to the wire viewangles
// Degrades to (1) when the bridge is not ready, the schema is offline, or
// the patterns are unresolved.
void correct_spread(UserCmdRef& cmd);

} // namespace hvh::features::spread
