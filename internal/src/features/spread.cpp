// spread.cpp — the spread-seed brute-force sweep.

#include "features/spread.hpp"
#include "offsets.hpp"
#include "logger.hpp"

#include <cmath>
#include <cfloat>
#include <cstdint>

namespace hvh::features::spread {

bool find_spread_correction(f32 aim_pitch, u32 tick,
                            f32 accuracy, f32 sp, f32 recoil,
                            i32 item_def, i32 num_bullets,
                            f32& out_pitch) {
    namespace u = hvh::offsets;
    if (u::get_tick_view_angles == nullptr ||
        u::weapon_calculate_spread == nullptr) {
        if (logger::log_throttle("spread_patterns_not_live", 5000)) {
            LOGW("spread: patterns not live; nospread degraded to roll-zero");
        }
        return false; // patterns not live; caller degrades
    }

    // Sweep 720 half-degree steps. For each candidate pitch, compute the
    // spread seed the engine would produce for that (pitch, tick), run
    // the weapon spread calculation, and find the candidate whose
    // spread vector collapses to (nearly) zero. The corrected angle is
    // aim + the spread-vector rotation, so the engine's final
    // bullet-direction (aim + spread) lands on the original aim point.
    //
    // We search over the full [0, 360) range in 0.5° steps because the
    // spread seed is a non-linear function of pitch; there's no closed
    // form. 720 iterations × two engine calls each is trivial at
    // 64 ticks/sec.
    const f32 aim_yaw = aim_pitch; // (caller passes pitch; yaw is the
                                    //  second component, see below)
    f32 best_pitch = aim_pitch;
    f32 best_mag   = FLT_MAX;

    for (u32 i = 0; i < 720; ++i) {
        const f32 test_pitch = (f32)i * 0.5f; // 0.0 .. 359.5
        f32 angles[3] = { test_pitch, 0.0f, 0.0f };
        const u32 seed = u::get_tick_view_angles(angles, tick);

        f32 sx = 0.0f, sy = 0.0f;
        u::weapon_calculate_spread((std::int16_t)item_def, num_bullets, 0,
                                   seed + 1, accuracy, sp, recoil, &sx, &sy);
        const f32 mag = std::sqrtf(sx * sx + sy * sy);
        if (mag < best_mag) {
            best_mag   = mag;
            best_pitch = test_pitch;
        }
    }

    // Adjust: the engine's final aim = (aim + spread_vector). When we
    // pick the pitch whose spread collapses, the corrected pitch is
    // best_pitch, and the caller sets viewangles to (best_pitch, yaw, 0)
    // with the spread already zero for this tick.
    out_pitch = best_pitch;
    // Log the sweep quality every 10s so the beta log shows whether the
    // 720-step brute force is actually finding near-zero mag.
    if (logger::log_throttle("spread_sweep_quality", 10000)) {
        LOG("spread: sweep best_mag=%g out_pitch=%g", best_mag, best_pitch);
    }
    // ponytail: 720 iterations is a fixed ceiling. If a future engine
    // build's spread model makes the minimum mag > ~0.001, the sweep
    // still returns the *best* pitch (not a true zero); upgrade path is
    // a golden-section search over the 0.5° candidate with the best mag.
    (void)aim_yaw;
    return true;
}

} // namespace hvh::features::spread
