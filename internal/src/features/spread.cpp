// spread.cpp — spread-seed nospread: the pitch/roll brute-force sweep plus
// the velocity-spread tickbase sweep.
//
// The engine's spread model is deterministic per tick: given the view
// angles, the tick number, and the weapon's accuracy/spread/recoil state,
// `get_tick_view_angles` produces a 32-bit seed and
// `weapon_calculate_spread` produces the inaccuracy vector. The seed
// sweep (find_spread_correction / find_seed_fix) searches pitch in
// half-degree steps, finds the candidate whose spread vector collapses to
// ~zero, and returns the corrected roll that cancels the residual
// direction — so the engine's final bullet direction (aim + spread) lands
// on the aim point.
//
// correct_spread is the full nospread path, run from the pipeline when
// ragebot.nospread || triggerbot.nospread is on:
//   1. force_no_spread — the roll-zero base, always applied (last resort)
//   2. aim-velocity gate: a fast crosshair already owns the big inaccuracy
//   3. airborne gate: falling/jumping spread cannot be fought
//   4. inaccuracy budget: the pawn's m_flSpread / m_flInaccuracy (schema
//      live) bound the cone the seed has to stay inside; both ~0 means
//      the roll-zero is already the whole correction
//   5. tickbase sweep [-4, 0]: the claim tick whose historical
//      forward/sidestep signature opposes the current one (velocity
//      spread correction)
//   6. seed sweep at the chosen claim tick
// Every gate degrades to (1): the caller sees the same contract as before
// — a sane wire angle, never garbage.

#include "features/spread.hpp"
#include "usercmd_ref.hpp"
#include "core/math.hpp"
#include "schema.hpp"
#include "offsets.hpp"
#include "logger.hpp"

#include <cmath>
#include <cfloat>
#include <cstdint>
#include <cstring>

namespace hvh::features::spread {

namespace {

// Sweep ceilings + gate thresholds.
// ponytail: kFlickGateDegPerTick is a fixed threshold; the upgrade path is
// reading the weapon's turn-inaccuracy model (m_flTurningInaccuracy) and
// comparing against that budget instead.
constexpr f32 kFlickGateDegPerTick = 2.0f; // deg/tick above which the flick owns the inaccuracy
constexpr f32 kAirborneVEps = 0.5f;         // u/s of z-velocity that counts as "not grounded"
constexpr f32 kBudgetEps = 0.0005f;         // inaccuracy budget under which the cone is "collapsed"
constexpr u32 kMoveHistLen = 5;             // tickbase sweep range [-4, 0]

// Per-usercmd forward/sidestep signature history: the tickbase sweep needs
// the historical input signature the server already simulated. The
// pipeline sees every usercmd once, so the last five are remembered here.
// A slot that never ran (nospread off, or pre-launch) is zero = "assume
// stopped", the conservative cost.
struct MoveSig { f32 fwd, side; };
MoveSig g_move_hist[kMoveHistLen] = {};

// Aim-velocity gate: previous wire viewangles + the tick they arrived in.
f32 g_prev_va[3] = {};
u32 g_prev_va_tick = 0;
bool g_prev_va_has = false;

// Airborne fallback: previous bridge local z + tick, used when the schema's
// m_vecAbsVelocity is not readable (the bridge mirrors local_pos, not
// local velocity).
f32 g_prev_local_z = 0.0f;
u32 g_prev_local_z_tick = 0;
bool g_local_z_has = false;

// Full seed correction: returns the corrected pitch AND the roll that
// cancels the residual seed direction (velocity's adj_angle). The public
// find_spread_correction is a thin wrapper that drops the roll.
bool find_seed_fix(f32 aim_pitch, f32 aim_yaw, u32 tick,
                   f32 accuracy, f32 sp, f32 recoil,
                   i32 item_def, i32 num_bullets,
                   f32& out_pitch, f32& out_roll) {
    namespace u = hvh::offsets;
    if (u::get_tick_view_angles == nullptr ||
        u::weapon_calculate_spread == nullptr)
        return false; // patterns not live; caller degrades

    f32 best_pitch = aim_pitch, best_roll = 0.0f;
    f32 best_mag   = FLT_MAX;
    bool found = false;

    // 720 half-degree steps: the spread seed is a non-linear function of
    // pitch, no closed form. 720 iterations x a couple of engine calls is
    // trivial at 64 ticks/sec.
    for (u32 i = 0; i < 720; ++i) {
        const f32 test_pitch = (f32)i * 0.5f; // 0.0 .. 359.5
        f32 angles[3] = { test_pitch, aim_yaw, 0.0f };
        const u32 seed = u::get_tick_view_angles(angles, tick);

        f32 sx = 0.0f, sy = 0.0f;
        u::weapon_calculate_spread((std::int16_t)item_def, num_bullets, 0,
                                   seed + 1, accuracy, sp, recoil, &sx, &sy);
        const f32 mag = std::sqrtf(sx * sx + sy * sy);
        if (mag >= best_mag) continue;
        best_mag = mag;
        best_pitch = test_pitch;
        // Corrected angle: pitch back up by the spread magnitude, roll to
        // cancel the spread direction.
        best_roll = -std::atan2f(sx, sy) * RAD2DEG;

        // Confirm like velocity does: the corrected angle must land in the
        // same seed bucket, i.e. the engine's final bullet direction
        // (aim + spread) lands on the original aim point.
        f32 adj[3] = { aim_pitch + std::atanf(mag) * RAD2DEG, aim_yaw, best_roll };
        if (u::get_tick_view_angles(adj, tick) == seed) {
            out_pitch = adj[0];
            out_roll  = best_roll;
            found = true;
            break;
        }
    }
    if (!found) {
        // No bucket matched exactly (the engine's spread model shifted):
        // hand back the best-magnitude candidate so the correction still
        // applies as well as it can.
        out_pitch = best_pitch;
        out_roll  = best_roll;
    }
    return true;
}

// Write corrected wire viewangles (pitch/yaw/roll) into the usercmd, proto
// surface when live, legacy offsets otherwise. No-op when neither is
// present — same contract as force_no_spread.
static void write_wire_angles(UserCmdRef& cmd, f32 pitch, f32 yaw, f32 roll) {
    auto* pb = cmd.proto ? cmd.proto->mutable_base() : nullptr;
    if (pb && pb->mutable_viewangles()) {
        auto* va = pb->mutable_viewangles();
        va->m_x = pitch;
        va->m_y = yaw;
        va->m_z = roll;
        va->m_has_bits.set(0b111); // x|y|z set
        return;
    }
    if (hvh::offsets::usercmd::viewangles != 0) {
        auto* p = reinterpret_cast<u8*>(cmd.cmd);
        const u32 off = hvh::offsets::usercmd::viewangles;
        *reinterpret_cast<f32*>(p + off)     = pitch;
        *reinterpret_cast<f32*>(p + off + 4) = yaw;
        *reinterpret_cast<f32*>(p + off + 8) = roll;
    }
}

} // namespace

bool find_spread_correction(f32 aim_pitch, u32 tick,
                            f32 accuracy, f32 sp, f32 recoil,
                            i32 item_def, i32 num_bullets,
                            f32& out_pitch) {
    f32 out_roll;
    if (!find_seed_fix(aim_pitch, 0.0f, tick, accuracy, sp, recoil,
                       item_def, num_bullets, out_pitch, out_roll)) {
        if (logger::log_throttle("spread_patterns_not_live", 5000)) {
            LOGW("spread: patterns not live; nospread degraded to roll-zero");
        }
        return false;
    }
    if (logger::log_throttle("spread_sweep_quality", 10000)) {
        LOG("spread: sweep pitch=%g roll=%g", out_pitch, out_roll);
    }
    // ponytail: 720 half-degree steps is a fixed ceiling. If a future
    // engine build's spread model makes the minimum mag > ~0.001, the
    // sweep still returns the *best* pitch (not a true zero); upgrade
    // path is a golden-section search over the 0.5° candidate with the
    // best mag.
    return true;
}

void correct_spread(UserCmdRef& cmd) {
    auto& s = settings();
    if (!s.ragebot.nospread && !s.triggerbot.nospread) {
        // Gate off: clear the signature history so a re-enable does not
        // sweep over stale inputs.
        for (auto& m : g_move_hist) m = MoveSig{};
        g_prev_va_has = false;
        return;
    }

    // 1. Base correction, always: the roll-zero last-resort path. Every
    //    gate below degrades to this.
    force_no_spread(cmd);

    BridgeSnapshot b{};
    read_bridge(b);
    if (!b.ready) return;

    // Remember this usercmd's forward/sidestep signature: hist[0] = current
    // usercmd, hist[j] = the usercmd j ticks ago (when every prior tick
    // ran this feature).
    for (u32 j = kMoveHistLen - 1; j > 0; --j) g_move_hist[j] = g_move_hist[j - 1];
    g_move_hist[0] = { cmd.forwardmove, cmd.sidemove };

    // 2. Aim-velocity gate: a fast crosshair already carries a large
    //    inaccuracy from the flick; fighting it with the seed adds noise.
    //    Compare against the previous tick's wire viewangles (static).
    {
        const f32 va[3] = { cmd.viewangles[0], cmd.viewangles[1], cmd.viewangles[2] };
        if (g_prev_va_has) {
            const u32 dticks = (b.tick > g_prev_va_tick) ? (b.tick - g_prev_va_tick) : 1;
            const f32 spd = std::fmaxf(
                std::fabs(angle_diff(va[1], g_prev_va[1])) / (f32)dticks,
                std::fabs(angle_diff(va[0], g_prev_va[0])) / (f32)dticks);
            if (spd > kFlickGateDegPerTick) {
                g_prev_va[0] = va[0]; g_prev_va[1] = va[1]; g_prev_va[2] = va[2];
                g_prev_va_has = true;
                g_prev_va_tick = b.tick;
                if (logger::log_throttle("spread_flick_skip", 5000)) {
                    LOG("spread: crosshair moving %g deg/tick; correction skipped", spd);
                }
                return; // roll-zero stands
            }
        }
        g_prev_va[0] = va[0]; g_prev_va[1] = va[1]; g_prev_va[2] = va[2];
        g_prev_va_has = true;
        g_prev_va_tick = b.tick;
    }

    // 3. Airborne gate: a non-zero z-velocity (rising or falling) means
    //    the air inaccuracy budget is already huge; skip the correction
    //    and keep the roll-zero.
    {
        f32 vz = 0.0f;
        bool vz_known = false;
        if (b.local_pawn != 0 && schema::ready()) {
            const u32 off = schema::field_offset("CCSGPlayerPawn", "m_vecAbsVelocity");
            if (off != 0) {
                f32 v[3];
                std::memcpy(v, (const f32*)(b.local_pawn + off), sizeof(v));
                vz = v[2];
                vz_known = true;
            }
        }
        if (!vz_known) {
            // Fallback: the bridge mirrors local_pos, not local velocity.
            // z-delta over the last two snapshots, normalized by the tick
            // span. A respawn/teleport shows up as a one-shot spike —
            // acceptable, it only skips one tick of correction.
            if (g_local_z_has && b.local_pawn != 0 && b.tick > g_prev_local_z_tick) {
                vz = (b.local_pos[2] - g_prev_local_z) / (f32)(b.tick - g_prev_local_z_tick);
                vz_known = true;
            }
            g_prev_local_z = b.local_pos[2];
            g_local_z_has = true;
            g_prev_local_z_tick = b.tick;
        }
        if (vz_known && std::fabs(vz) > kAirborneVEps) {
            if (logger::log_throttle("spread_airborne_skip", 5000)) {
                LOG("spread: airborne (vz=%g); correction skipped", vz);
            }
            return; // roll-zero stands
        }
    }

    // 4. Inaccuracy budget (schema live): the pawn's m_flSpread +
    //    m_flInaccuracy tell us how wide the cone is; the seed sweep aims
    //    to keep the seed inside it. When both resolve and are ~0 the cone
    //    is already collapsed — the roll-zero is the whole correction.
    f32 spread_val = 0.0f, inacc_val = 0.0f;
    bool spread_read = false, inacc_read = false;
    if (b.local_pawn != 0 && schema::ready()) {
        if (const u32 off = schema::field_offset("CCSGPlayerPawn", "m_flSpread")) {
            spread_val = *reinterpret_cast<const f32*>(b.local_pawn + off);
            spread_read = true;
        }
        if (const u32 off = schema::field_offset("CCSGPlayerPawn", "m_flInaccuracy")) {
            inacc_val = *reinterpret_cast<const f32*>(b.local_pawn + off);
            inacc_read = true;
        }
    }
    if (spread_read && inacc_read &&
        spread_val < kBudgetEps && inacc_val < kBudgetEps) {
        return; // cone already zero; roll-zero stands
    }

    // 5. Velocity spread correction: the engine adds velocity-based
    //    inaccuracy while the player moves. Sweep the tickbase claim over
    //    [local_tickbase - 4, local_tickbase] and pick the tick whose
    //    historical forward/sidestep signature opposes the current one —
    //    the displacement between claim tick and crosshair tick then
    //    cancels (moved out and back), so that tickbase's velocity cost
    //    is halved.
    i32 claim = (i32)b.local_tickbase;
    if (cmd.forwardmove != 0.0f || cmd.sidemove != 0.0f) {
        f32 best_cost = FLT_MAX;
        i32 best_j = 0;
        for (i32 j = 0; j < (i32)kMoveHistLen; ++j) {
            const MoveSig& h = g_move_hist[j];
            f32 cost = 0.5f * (std::fabs(h.fwd) + std::fabs(h.side));
            const bool opp = (h.fwd * cmd.forwardmove < 0.0f) ||
                             (h.side * cmd.sidemove < 0.0f);
            if (opp) cost *= 0.5f;
            if (cost < best_cost) { best_cost = cost; best_j = j; }
            // Ties keep the smallest j (newest tickbase = least displacement).
        }
        if (best_j > 0) {
            claim = (i32)b.local_tickbase - best_j;
            if (claim < 0) claim = 0; // game-start guard
            cmd.tickbase = claim;
            if (logger::log_throttle("spread_tickbase_sweep", 10000)) {
                LOG("spread: tickbase sweep j=%d cost=%g (fwd=%g side=%g)",
                    best_j, best_cost, cmd.forwardmove, cmd.sidemove);
            }
        }
    }

    // 6. Seed sweep at the chosen claim tick: collapse the residual seed
    //    spread and cancel its direction with the roll. Patterns live ->
    //    real correction; otherwise the roll-zero from step 1 stands.
    const u32 seed_tick = (claim < 0) ? 0 : (u32)claim;
    f32 out_pitch = cmd.viewangles[0], out_roll = 0.0f;
    if (find_seed_fix(cmd.viewangles[0], cmd.viewangles[1], seed_tick,
                      inacc_read ? inacc_val : 0.0f,
                      spread_read ? spread_val : 0.0f,
                      0.0f, // ponytail: recoil index needs the weapon entity
                            // (this build has no handle->entity resolver);
                            // 0 = seed-only component of the spread.
                      0, 1, // item_def: same ceiling; num_bullets = 1
                      out_pitch, out_roll)) {
        write_wire_angles(cmd, out_pitch, cmd.viewangles[1], out_roll);
    }
}

} // namespace hvh::features::spread
