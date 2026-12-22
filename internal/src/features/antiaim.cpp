// antiaim.cpp — fake wire angles + pitch/peek modes.
//
// Writes a *fake* yaw into the usercmd's wire viewangles slot so the
// server resolves the local player against a misleading pose. The
// silent-aim angles the ragebot wrote this tick are kept separate
// (in ref.silent_aim) so the shot still lands on the real target even
// when the wire angle is a desync.
//
// The mode is picked from s.antiaim.mode. The pitch mode (s.antiaim.pitch_mode)
// sets the wire pitch independently of the yaw fake:
//   0 down  — pitch = -88 (max down), the standard anti-resolver floor
//   1 up    — pitch = +88
//   2 zero  — pitch = 0
//   3 shot  — pitch tracks the shot (the ragebot's silent_aim pitch)
//
// on-shot: when s.antiaim.on_shot is set and the ragebot fired this tick
// (ref.silent_aim_fired != 0), the wire angle for this tick is the REAL
// angle (the resolver-committed or the silent-aim), not a fake. The
// next tick reverts to the fake. This is the "real angle on the shot
// tick, desync on every other tick" pattern that hides the resolver's
// lockout from the server's pose history.
//
// fakelag: the choke is expressed as a wire-angle hold (the fake angle
// is held constant across the choke window so the server sees no
// motion) + a tickbase claim one tick before the window ends, so the
// first un-chocked tick resolves against the fresh pose. The actual
// choke (dropping local player simulation ticks) needs the local
// pawn's m_bSimulationEnabled or the tickbase claim; the tickbase
// claim is the part this feature owns when s.antiaim.fakelag_chokes > 0.

#include "features/antiaim.hpp"
#include "features/resolver.hpp"
#include "core/math.hpp"
#include "logger.hpp"

#include <cmath>
#include <cstdlib>
#include <random>

namespace hvh::features::antiaim {

namespace {

// Per-session RNG for the jitter mode, seeded once.
std::mt19937 g_rng{ (u32)std::random_device{}() };

// The spin phase, advanced each tick.
f32 g_spin_phase = 0.0f;

// The fakelag window counter (ticks into the current choke).
i32 g_fakelag_counter = 0;

// Last committed real + fake yaw, for the menu's live AA visualizer.
// Updated at the end of every run(); zero until the first run.
f32 g_last_real_yaw = 0.0f;
f32 g_last_fake_yaw = 0.0f;

f32 jitter_yaw(const Settings& s) {
    std::uniform_real_distribution<f32> d(-s.antiaim.jitter_range, s.antiaim.jitter_range);
    return d(g_rng);
}

f32 pitch_for_mode(u32 mode, f32 shot_pitch) {
    switch (mode) {
    case 0:  return -88.0f;
    case 1:  return  88.0f;
    case 3:  return  shot_pitch;
    case 2:
    default: return   0.0f;
    }
}

} // namespace

void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s) {
    auto& aa = s.antiaim;
    if (!aa.enabled || !b.ready) return;

    // The "real" yaw this tick: the silent-aim if the ragebot fired, else
    // the local wire viewangles. This is what on-shot reverts to.
    const f32 real_yaw   = (cmd.silent_aim_fired != 0.0f) ? cmd.silent_aim[1] : cmd.viewangles[1];
    const f32 shot_pitch = (cmd.silent_aim_fired != 0.0f) ? cmd.silent_aim[0] : cmd.viewangles[0];
    const bool on_shot  = aa.on_shot && cmd.silent_aim_fired != 0.0f;

    // The on-shot tick gets the real angle; every other tick gets a fake.
    if (on_shot) {
        cmd.viewangles[0] = pitch_for_mode(aa.pitch_mode, shot_pitch);
        cmd.viewangles[1] = real_yaw;
        g_last_real_yaw = real_yaw;
        g_last_fake_yaw = real_yaw;
        return;
    }

    f32 fake_yaw;
    switch (aa.mode) {
    case 1: // spin
    {
        g_spin_phase += aa.spin_speed * 3.5f * 64.0f; // 3.5°/tick at speed 1
        fake_yaw = norm_yaw(real_yaw + g_spin_phase);
        break;
    }
    case 3: // fakelag — hold the angle across the choke window
    {
        const u32 chokes = aa.fakelag_chokes;
        if (chokes == 0) { fake_yaw = real_yaw; break; }
        if (g_fakelag_counter < 0 || (u32)g_fakelag_counter >= chokes) {
            // Window start: roll a new hold value.
            fake_yaw = norm_yaw(real_yaw + jitter_yaw(s));
            g_fakelag_counter = 0;
        } else {
            // Inside the window: hold the same value so the server sees
            // no pose motion.
            fake_yaw = cmd.viewangles[1]; // the value we wrote last tick
        }
        ++g_fakelag_counter;
        // One tick before the window ends, claim the tickbase so the
        // first un-chocked tick resolves against the fresh pose.
        if ((u32)g_fakelag_counter == chokes) {
            cmd.tickbase = (i32)b.local_tickbase - 1;
        }
        break;
    }
    case 4: // quickpeek — a small peek on the attack edge only
    {
        const bool peeking = (cmd.buttons & 0x0002) != 0; // IN_ATTACK
        fake_yaw = peeking ? norm_yaw(real_yaw + 2.0f) : real_yaw;
        break;
    }
    case 5: // on-shot — covered above (on_shot path returned already);
    default: // 0 = jitter, 2 = desync
    case 0:
    case 2:
    {
        fake_yaw = norm_yaw(real_yaw + jitter_yaw(s));
        break;
    }
    }

    cmd.viewangles[0] = pitch_for_mode(aa.pitch_mode, shot_pitch);
    cmd.viewangles[1] = fake_yaw;

    g_last_real_yaw = real_yaw;
    g_last_fake_yaw = fake_yaw;
}

f32 last_real_yaw() {
    return g_last_real_yaw;
}

f32 last_fake_yaw() {
    return g_last_fake_yaw;
}

} // namespace hvh::features::antiaim
