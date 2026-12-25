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
//   0 down  — pitch = real pitch - jitter_range (fake low)
//   1 up    — pitch = real pitch + jitter_range
//   2 zero  — pitch = 0
//   3 shot  — pitch = real pitch on the shot tick, down otherwise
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
//
// velocity refinements (ported this pass):
//
//   correct_movement — after the fake yaw is committed, re-project the
//     player's movement intent (the forwardmove/leftmove the input
//     system produced for the *real* angle) into the *fake* angle
//     frame. Without this the server sees the player "sidestep" the
//     direction they intended, because the movement vector is relative
//     to the view angles. The correction keeps the player moving where
//     they actually want to go even while the wire yaw is faked.
//
//   backstab_avoid — when enabled, a *knife* enemy within 350u gets the
//     fake yaw aimed at it when it sits behind our back (>120° from our
//     view yaw), so the server resolves a backstab on us. The server
//     resolver sees a "you're facing the enemy" pose, so the enemy's
//     resolver has to commit to your pose to land a hit; the backstab
//     damage table is the incentive. This is the velocity
//     knife-avoidance technique.
//
//   backstab_avoid is gated on s.antiaim.backstab_avoid (on by default)
//   and only kicks in when an enemy is actually within the 350u radius.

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

f32 pitch_for_mode(u32 mode, f32 real_pitch, bool on_shot, f32 jitter_range) {
    switch (mode) {
    case 0:  return real_pitch - jitter_range; // down: fake low relative to the real view
    case 1:  return real_pitch + jitter_range;  // up: fake high
    case 2:  return 0.0f;                       // zero: flat wire pitch
    case 3:
    default: return on_shot ? real_pitch : (real_pitch - jitter_range); // shot: real on the shot tick, down otherwise
    }
}

// Project (fx, fy) from the *real* angle frame into the *fake* angle
// frame, given the yaw delta d (degrees). The input system produced
// (fx, fy) relative to the real view yaw; to keep the player moving in
// the same *world* direction under the fake yaw we rotate the intent
// by d:
//   new_fx = fx * cos(d) - fy * sin(d)
//   new_fy = fx * sin(d) + fy * cos(d)
void reproject_movement(f32 d_deg, f32 fx, f32 fy, f32& nfx, f32& nfy) {
    const f32 d = d_deg * DEG2RAD;
    const f32 c = std::cosf(d), s = std::sinf(d);
    nfx = fx * c - fy * s;
    nfy = fx * s + fy * c;
}

// The nearest enemy with a knife-class weapon within `radius` of the
// local player's origin. The local team id is recovered from the
// snapshot: the walk that fills the bridge carries the local pawn as its
// own entry (same team), so matching `b.local_pawn` recovers it.
// Returns false when no knife enemy qualifies (no local-team entry is
// not fatal: teammates can't knife-stab us, so the team gate is a
// best-effort exclusion, not a requirement).
bool nearest_knife_enemy_in(const BridgeSnapshot& b, f32 radius,
                            const Vec3& me, EnemyEntry* out) {
    u32 my_team = 0;
    for (u32 i = 0; i < b.enemy_count && i < BRIDGE_MAX_ENEMIES; ++i) {
        if (b.enemies[i].pawn == b.local_pawn && b.enemies[i].pawn != 0) {
            my_team = b.enemies[i].team;
            break;
        }
    }
    f32 best = radius * radius;
    bool found = false;
    for (u32 i = 0; i < b.enemy_count && i < BRIDGE_MAX_ENEMIES; ++i) {
        const EnemyEntry& e = b.enemies[i];
        if (!e.alive || e.pawn == 0) continue;
        if (my_team != 0 && e.team == my_team) continue;
        if (e.weapon != 32) continue; // knife class slot in the weapon handle
        const Vec3 p{ e.pos[0], e.pos[1], e.pos[2] };
        const f32 dx = p.x - me.x, dy = p.y - me.y, dz = p.z - me.z;
        const f32 d2 = dx*dx + dy*dy + dz*dz;
        if (d2 < best) { best = d2; *out = e; found = true; }
    }
    return found;
}

} // namespace

void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s) {
    auto& aa = s.antiaim;
    if (!aa.enabled || !b.ready) return;

    // One line when the active AA mode changes, so the beta log shows
    // which mode the menu is actually driving. Throttled as insurance
    // against a menu toggle that flips every tick.
    {
        static u32 s_last_mode = 0xFFFFFFFFu;
        if (aa.mode != s_last_mode) {
            s_last_mode = aa.mode;
            if (logger::log_throttle("antiaim_mode_change", 5000)) {
                LOG("antiaim: mode changed to %u (pitch_mode=%u)",
                    aa.mode, aa.pitch_mode);
            }
        }
    }

    // The "real" yaw this tick: the silent-aim if the ragebot fired, else
    // the local wire viewangles. This is what on-shot reverts to.
    const f32 real_yaw   = (cmd.silent_aim_fired > 0.5f) ? cmd.silent_aim[1] : cmd.viewangles[1];
    const f32 real_pitch = (cmd.silent_aim_fired > 0.5f) ? cmd.silent_aim[0] : cmd.viewangles[0];
    const bool on_shot   = aa.on_shot && cmd.silent_aim_fired > 0.5f;

    // Movement intent captured *before* the fake yaw lands, so the
    // correction can re-project it into the rotated frame.
    const f32 move_fwd  = cmd.forwardmove;
    const f32 move_side = cmd.sidemove;
    const Vec3 me{ b.local_pos[0], b.local_pos[1], b.local_pos[2] };

    // correct_movement helper: rotate the (forward, sidestep) intent by the
    // tick's actual yaw delta (shortest arc) into the fake frame.
    const auto correct_move = [&](f32 fake) {
        if (!(aa.correct_movement && (move_fwd != 0.0f || move_side != 0.0f))) return;
        const f32 d = norm_yaw(fake - real_yaw); // shortest arc, in (-180, 180]
        f32 nf, ns;
        reproject_movement(d, move_fwd, move_side, nf, ns);
        cmd.forwardmove = nf;
        cmd.sidemove    = ns;
    };

    // Post-shot desync: when on_shot fired this tick we committed the real
    // yaw to the wire. The next ticks must re-assert the fake so the
    // resolver's lockout reads against a desynced pose history. Counter is
    // in ticks; it arms to 4 (a short window — enough to flip the
    // resolver's state, short enough that the server's pose history still
    // trusts the real shot) and decays by one per tick while armed.
    {
        static i32 s_postshot_ticks = 0;
        if (on_shot) {
            s_postshot_ticks = 4;
        }
        const bool postshot_window = s_postshot_ticks > 0;
        if (postshot_window) --s_postshot_ticks;
        // The on-shot tick: commit the real angle.
        if (on_shot) {
            g_last_real_yaw = real_yaw;
            g_last_fake_yaw = real_yaw;
            cmd.viewangles[0] = real_pitch; // no fake pitch on the shot itself
            cmd.viewangles[1] = real_yaw;
            correct_move(real_yaw);
            return;
        }
        // Post-shot window: re-assert the fake for the desync.
        if (postshot_window && aa.on_shot) {
            const f32 fake = norm_yaw(real_yaw + jitter_yaw(s));
            g_last_real_yaw = real_yaw;
            g_last_fake_yaw = fake;
            cmd.viewangles[0] = real_pitch - aa.jitter_range; // "else down" per the shot-pitch mode
            cmd.viewangles[1] = fake;
            correct_move(fake);
            return;
        }
    }

    f32 fake_yaw;

    // Backstab avoidance: when a *knife* enemy is within 350u and sits
    // behind our back (our view yaw faces >120° away from it), rotate the
    // fake yaw to face them so the server resolves a backstab on us. The
    // backstab damage table is the incentive. No knife enemy in range, or
    // we're already facing it: fall through to the normal AA mode.
    if (aa.backstab_avoid) {
        EnemyEntry near{};
        if (nearest_knife_enemy_in(b, 350.0f, me, &near)) {
            const f32 tx = near.pos[0] - me.x;
            const f32 ty = near.pos[1] - me.y;
            const f32 toward = std::atan2f(ty, tx) * RAD2DEG;
            const f32 behind = std::fabs(norm_yaw(toward - real_yaw)); // 0..180
            if (behind > 120.0f) {
                fake_yaw = norm_yaw(toward);
                g_last_real_yaw = real_yaw;
                g_last_fake_yaw = fake_yaw;
                cmd.viewangles[0] = pitch_for_mode(aa.pitch_mode, real_pitch, false, aa.jitter_range);
                cmd.viewangles[1] = fake_yaw;
                correct_move(fake_yaw);
                return;
            }
        }
    }

    switch (aa.mode) {
    case 1: // spin
    {
        g_spin_phase += aa.spin_speed * 3.5f; // 3.5 deg/tick at speed 1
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

    cmd.viewangles[0] = pitch_for_mode(aa.pitch_mode, real_pitch, false, aa.jitter_range);
    cmd.viewangles[1] = fake_yaw;

    // correct_movement: re-project the input system's forward/left move
    // from the real angle frame into the fake angle frame so the player
    // moves where they *intended* even though the server sees a
    // rotated pose. Without this the player "sidesteps" the direction
    // they wanted to go, which is the classic desync-feel bug. The delta
    // is this tick's actual rotation (shortest arc via norm_yaw).
    correct_move(fake_yaw);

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
