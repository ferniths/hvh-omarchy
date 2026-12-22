// spread.cpp — nospread via the spread-seed brute force (velocity's
// shared::find_spread_correction, ported).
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

#pragma once
#include "bridge.hpp"
#include "core/settings.hpp"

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

} // namespace hvh::features::spread
