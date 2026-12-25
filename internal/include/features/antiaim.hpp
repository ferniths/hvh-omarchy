// antiaim.hpp — fake wire angles (desync) + pitch/peek modes.
//
// The anti-aim writes *fake* angles into the usercmd's wire viewangles so
// the server resolves the local player against a misleading pose, while
// the silent-aim angles (if the ragebot set them this tick) are kept
// separate so the shot lands on the real target.
//
// run() is called after the ragebot, in the CreateMove pipeline, so the
// desync can decide whether to overwrite the silent-aim with a fake angle
// (desync / off-shot ticks) or leave the real angle (on-shot ticks, when
// s.antiaim.on_shot is set and the ragebot fired this tick).
//
// Modes (s.antiaim.mode):
//   0 = jitter — random yaw offset within +/antiaim.jitter_range
//   1 = spin   — continuous rotation at antiaim.spin_speed (yaw advances
//                each tick by spin_speed * 3.5 * 64 deg)
//   2 = desync — fake yaw far from real, real angles on shot ticks
//   3 = fakelag — choke antiaim.fakelag_chokes ticks (skip local player
//                simulation; expressed as a wire-angle hold + tickbase)
//   4 = quickpeek — small on-tick peek on the attack edge
//   5 = on-shot — real angle only when a shot was committed, else zero
//
// Pitch modes (s.antiaim.pitch_mode): 0=down, 1=up, 2=zero, 3=shot.
//   0 down  — wire pitch = real pitch - jitter_range (fake low)
//   1 up    — wire pitch = real pitch + jitter_range
//   2 zero  — wire pitch = 0.0f
//   3 shot  — wire pitch = real pitch on the shot tick, else down

#pragma once
#include "bridge.hpp"
#include "usercmd_ref.hpp"
#include "core/settings.hpp"

namespace hvh::features::antiaim {

// Write the fake wire angles into ref.viewangles (which apply_silent_aim
// will publish when it fires) or set the on-shot / fakelag flags on the
// usercmd. No-op when anti-aim is disabled.
void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s);

// Introspection for the menu's live AA visualizer: the last real + fake
// yaw the feature committed this session. Both are 0.0f until run() has
// executed at least once with AA enabled. Read-only, safe to call from
// the render thread.
f32 last_real_yaw();
f32 last_fake_yaw();

} // namespace hvh::features::antiaim
